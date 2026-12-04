#include "net/soul_trade_net.hpp"

#include <algorithm>
#include <cstring>

#include "symbols/cvaos_symbols.hpp"

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <cerrno>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

namespace aria::net {
namespace {

using namespace aria::symbols::cvaos_us;

constexpr uint8_t kPacketMagic[4] = {'A', 'S', 'L', 'T'};
constexpr size_t kHeaderSize = 8; // 4B magic + 1B version + 1B type + 2B payloadLen
constexpr uint8_t kProtocolVersion = 1;
constexpr uint16_t kMaxPayloadBytes = 256;

#if defined(_WIN32)
using NativeSocket = SOCKET;
constexpr NativeSocket kInvalidNativeSocket = INVALID_SOCKET;
void CloseNativeSocket(NativeSocket s) {
    if (s != INVALID_SOCKET) closesocket(s);
}
bool SetNonBlocking(NativeSocket s) {
    u_long mode = 1;
    return ioctlsocket(s, FIONBIO, &mode) == 0;
}
bool LastErrorWouldBlock() {
    const int e = WSAGetLastError();
    return e == WSAEWOULDBLOCK || e == WSAEINPROGRESS || e == WSAEALREADY;
}
#else
using NativeSocket = int;
constexpr NativeSocket kInvalidNativeSocket = -1;
void CloseNativeSocket(NativeSocket s) {
    if (s >= 0) close(s);
}
bool SetNonBlocking(NativeSocket s) {
    int flags = fcntl(s, F_GETFL, 0);
    if (flags < 0) return false;
    return fcntl(s, F_SETFL, flags | O_NONBLOCK) == 0;
}
void SuppressSigpipe(NativeSocket s) {
#if defined(SO_NOSIGPIPE)
    int opt = 1;
    setsockopt(s, SOL_SOCKET, SO_NOSIGPIPE, &opt, sizeof(opt));
#else
    (void)s;
#endif
}
bool LastErrorWouldBlock() {
    return errno == EWOULDBLOCK || errno == EAGAIN || errno == EINPROGRESS;
}
#endif

#if defined(_WIN32)
void SuppressSigpipe(NativeSocket) {}
#endif

constexpr uintptr_t kInvalidHandle = ~static_cast<uintptr_t>(0);

NativeSocket ToNative(uintptr_t h) {
    if (h == kInvalidHandle) return kInvalidNativeSocket;
    return static_cast<NativeSocket>(h);
}

uintptr_t FromNative(NativeSocket s) {
    if (s == kInvalidNativeSocket) return kInvalidHandle;
    return static_cast<uintptr_t>(s);
}

// Verified soul counts per type (soul_trade.c / ewram.h)
constexpr uint8_t kSoulTypeMax[3] = {56, 24, 36};

uint32_t SoulInvBaseOffset(uint8_t soulType) {
    switch (soulType) {
        case 0: return Ewram::RED_SOUL_INV;
        case 1: return Ewram::BLUE_SOUL_INV;
        case 2: return Ewram::YELLOW_SOUL_INV;
        default: return 0;
    }
}

void WriteU32LE(uint8_t* dst, uint32_t v) {
    dst[0] = static_cast<uint8_t>(v & 0xFFu);
    dst[1] = static_cast<uint8_t>((v >> 8) & 0xFFu);
    dst[2] = static_cast<uint8_t>((v >> 16) & 0xFFu);
    dst[3] = static_cast<uint8_t>((v >> 24) & 0xFFu);
}

} // namespace

SoulTradeNet& SoulTradeNet::Get() {
    static SoulTradeNet instance;
    return instance;
}

SoulTradeNet::SoulTradeNet() = default;

SoulTradeNet::~SoulTradeNet() {
    Disconnect();
}

bool SoulTradeNet::EnsureSocketsInitialized() {
#if defined(_WIN32)
    static bool s_initialized = false;
    static bool s_ok = false;
    if (!s_initialized) {
        WSADATA wsa{};
        s_ok = (WSAStartup(MAKEWORD(2, 2), &wsa) == 0);
        s_initialized = true;
    }
    return s_ok;
#else
    return true;
#endif
}

void SoulTradeNet::SetConfig(const config::NetworkConfig& cfg) {
    std::lock_guard<std::mutex> lock(m_mutex);
    const bool wasEnabled = m_config.enableSoulTradeNet;
    m_config = cfg;
    m_isHost = cfg.isHost;
    m_hostAddress = cfg.hostAddress;
    m_port = static_cast<uint16_t>(std::clamp(cfg.port, 1024, 65535));
    if (wasEnabled && !m_config.enableSoulTradeNet) {
        CloseSocketsUnlocked();
        m_state = LinkConnectionState::Disconnected;
        m_statusMessage = "Disabled";
    }
}

void SoulTradeNet::CloseSocketsUnlocked() {
    if (m_peerSocket != kInvalidHandle) {
        CloseNativeSocket(ToNative(m_peerSocket));
        m_peerSocket = kInvalidHandle;
    }
    if (m_listenSocket != kInvalidHandle) {
        CloseNativeSocket(ToNative(m_listenSocket));
        m_listenSocket = kInvalidHandle;
    }
    m_recvBuf.clear();
    m_hasPeerSioSlot = false;
    m_peerSioSlot = {};
    m_localOffer = SoulOffer{};
    m_peerOffer = SoulOffer{};
    m_pendingTradeCommit = false;
    m_boundPort = 0;
}

bool SoulTradeNet::StartHost(uint16_t port) {
    if (!EnsureSocketsInitialized()) return false;

    std::lock_guard<std::mutex> lock(m_mutex);
    CloseSocketsUnlocked();

    NativeSocket ls = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (ls == kInvalidNativeSocket) {
        m_state = LinkConnectionState::Error;
        m_statusMessage = "Failed to create listen socket";
        return false;
    }

    int opt = 1;
    setsockopt(ls, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char*>(&opt), sizeof(opt));
    SetNonBlocking(ls);

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    addr.sin_port = htons(port);

    if (bind(ls, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0 ||
        listen(ls, 1) != 0) {
        CloseNativeSocket(ls);
        m_state = LinkConnectionState::Error;
        m_statusMessage = "Failed to bind/listen on port " + std::to_string(port);
        return false;
    }

    sockaddr_in bound{};
    socklen_t boundLen = sizeof(bound);
    if (getsockname(ls, reinterpret_cast<sockaddr*>(&bound), &boundLen) == 0) {
        m_boundPort = ntohs(bound.sin_port);
    } else {
        m_boundPort = port;
    }

    m_listenSocket = FromNative(ls);
    m_isHost = true;
    m_port = m_boundPort;
    m_state = LinkConnectionState::Listening;
    m_statusMessage = "Hosting on port " + std::to_string(m_boundPort) + " (waiting for peer)";
    return true;
}

bool SoulTradeNet::ConnectToHost(const std::string& host, uint16_t port) {
    if (!EnsureSocketsInitialized() || host.empty() || port == 0) return false;

    std::lock_guard<std::mutex> lock(m_mutex);
    CloseSocketsUnlocked();

    addrinfo hints{};
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_protocol = IPPROTO_TCP;

    addrinfo* res = nullptr;
    const std::string portStr = std::to_string(port);
    if (getaddrinfo(host.c_str(), portStr.c_str(), &hints, &res) != 0 || !res) {
        m_state = LinkConnectionState::Error;
        m_statusMessage = "Could not resolve host: " + host;
        return false;
    }

    NativeSocket cs = socket(res->ai_family, res->ai_socktype, res->ai_protocol);
    if (cs == kInvalidNativeSocket) {
        freeaddrinfo(res);
        m_state = LinkConnectionState::Error;
        m_statusMessage = "Failed to create client socket";
        return false;
    }

    int nodelay = 1;
    setsockopt(cs, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&nodelay), sizeof(nodelay));
    SuppressSigpipe(cs);
    SetNonBlocking(cs);

#if defined(_WIN32)
    const int rc = connect(cs, res->ai_addr, static_cast<int>(res->ai_addrlen));
#else
    const int rc = connect(cs, res->ai_addr, res->ai_addrlen);
#endif
    freeaddrinfo(res);

    m_isHost = false;
    m_hostAddress = host;
    m_port = port;

    if (rc == 0) {
        m_peerSocket = FromNative(cs);
        m_state = LinkConnectionState::Connected;
        m_statusMessage = "Connected to " + host + ":" + portStr;
        return true;
    }

    if (LastErrorWouldBlock()) {
        m_peerSocket = FromNative(cs);
        m_state = LinkConnectionState::Connecting;
        m_statusMessage = "Connecting to " + host + ":" + portStr + "...";
        return true;
    }

    CloseNativeSocket(cs);
    m_state = LinkConnectionState::Error;
    m_statusMessage = "Connection refused: " + host + ":" + portStr;
    return false;
}

void SoulTradeNet::Disconnect() {
    std::lock_guard<std::mutex> lock(m_mutex);
    CloseSocketsUnlocked();
    m_state = LinkConnectionState::Disconnected;
    m_statusMessage = "Disconnected";
}

void SoulTradeNet::PollNetwork() {
    std::lock_guard<std::mutex> lock(m_mutex);

    // 1. Host: accept pending client connection non-blockingly.
    if (m_state == LinkConnectionState::Listening && m_listenSocket != kInvalidHandle) {
        sockaddr_in peerAddr{};
        socklen_t peerLen = sizeof(peerAddr);
        NativeSocket accepted = accept(ToNative(m_listenSocket),
                                       reinterpret_cast<sockaddr*>(&peerAddr), &peerLen);
        if (accepted != kInvalidNativeSocket) {
            int nodelay = 1;
            setsockopt(accepted, IPPROTO_TCP, TCP_NODELAY,
                       reinterpret_cast<const char*>(&nodelay), sizeof(nodelay));
            SuppressSigpipe(accepted);
            SetNonBlocking(accepted);
            m_peerSocket = FromNative(accepted);
            m_state = LinkConnectionState::Connected;
            char ipBuf[64]{};
            inet_ntop(AF_INET, &peerAddr.sin_addr, ipBuf, sizeof(ipBuf));
            m_statusMessage = std::string("Peer connected (") + ipBuf + ")";
        }
    }

    // 2. Client: check non-blocking connect completion via select(writefds).
    if (m_state == LinkConnectionState::Connecting && m_peerSocket != kInvalidHandle) {
        NativeSocket cs = ToNative(m_peerSocket);
        fd_set wfds;
        fd_set efds;
        FD_ZERO(&wfds);
        FD_ZERO(&efds);
        FD_SET(cs, &wfds);
        FD_SET(cs, &efds);
        timeval tv{0, 0};
#if defined(_WIN32)
        const int sel = select(0, nullptr, &wfds, &efds, &tv);
#else
        const int sel = select(cs + 1, nullptr, &wfds, &efds, &tv);
#endif
        if (sel > 0) {
            int sockErr = 0;
            socklen_t errLen = sizeof(sockErr);
            getsockopt(cs, SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&sockErr), &errLen);
            if (sockErr != 0 || FD_ISSET(cs, &efds)) {
                CloseSocketsUnlocked();
                m_state = LinkConnectionState::Error;
                m_statusMessage = "Connection failed";
                return;
            }
            if (FD_ISSET(cs, &wfds)) {
                m_state = LinkConnectionState::Connected;
                m_statusMessage = "Connected to " + m_hostAddress + ":" + std::to_string(m_port);
            }
        }
    }

    // 3. Connected: drain all available bytes and parse framed packets.
    if (m_state != LinkConnectionState::Connected || m_peerSocket == kInvalidHandle) {
        return;
    }

    NativeSocket ps = ToNative(m_peerSocket);
    uint8_t tmp[512];
    for (;;) {
        const int n = static_cast<int>(recv(ps, reinterpret_cast<char*>(tmp), sizeof(tmp), 0));
        if (n > 0) {
            m_recvBuf.insert(m_recvBuf.end(), tmp, tmp + n);
            if (m_recvBuf.size() > 16384) {
                // Guard against malformed peer flooding buffer.
                m_recvBuf.clear();
            }
        } else if (n == 0) {
            // Peer cleanly closed connection.
            CloseNativeSocket(ps);
            m_peerSocket = kInvalidHandle;
            m_hasPeerSioSlot = false;
            m_peerOffer = SoulOffer{};
            if (m_isHost && m_listenSocket != kInvalidHandle) {
                m_state = LinkConnectionState::Listening;
                m_statusMessage = "Peer disconnected; waiting for new peer";
            } else {
                m_state = LinkConnectionState::Disconnected;
                m_statusMessage = "Peer disconnected";
            }
            return;
        } else {
            if (!LastErrorWouldBlock()) {
                CloseNativeSocket(ps);
                m_peerSocket = kInvalidHandle;
                m_state = LinkConnectionState::Error;
                m_statusMessage = "Socket receive error";
            }
            break;
        }
    }

    // Parse complete packets in m_recvBuf
    size_t consumed = 0;
    while (m_recvBuf.size() - consumed >= kHeaderSize) {
        const uint8_t* p = m_recvBuf.data() + consumed;
        if (std::memcmp(p, kPacketMagic, 4) != 0) {
            ++consumed; // Resync on magic
            continue;
        }
        const uint8_t ver = p[4];
        const auto type = static_cast<PacketType>(p[5]);
        const uint16_t len = static_cast<uint16_t>(p[6] | (static_cast<uint16_t>(p[7]) << 8));
        if (ver != kProtocolVersion || len > kMaxPayloadBytes) {
            consumed += 4;
            continue;
        }
        if (m_recvBuf.size() - consumed < kHeaderSize + len) {
            break; // Wait for full payload
        }
        HandlePacket(type, p + kHeaderSize, len);
        ++m_packetsReceived;
        consumed += kHeaderSize + len;
    }
    if (consumed > 0) {
        m_recvBuf.erase(m_recvBuf.begin(), m_recvBuf.begin() + static_cast<std::ptrdiff_t>(consumed));
    }
}

bool SoulTradeNet::SendFramedPacket(PacketType type, const uint8_t* payload, uint16_t len) {
    if (m_state != LinkConnectionState::Connected || m_peerSocket == kInvalidHandle) return false;
    if (len > kMaxPayloadBytes) return false;

    uint8_t frame[kHeaderSize + kMaxPayloadBytes];
    std::memcpy(frame, kPacketMagic, 4);
    frame[4] = kProtocolVersion;
    frame[5] = static_cast<uint8_t>(type);
    frame[6] = static_cast<uint8_t>(len & 0xFFu);
    frame[7] = static_cast<uint8_t>((len >> 8) & 0xFFu);
    if (len > 0 && payload) {
        std::memcpy(frame + kHeaderSize, payload, len);
    }

    const size_t total = kHeaderSize + len;
#if defined(MSG_NOSIGNAL)
    constexpr int sendFlags = MSG_NOSIGNAL;
#else
    constexpr int sendFlags = 0;
#endif
    const int sent = static_cast<int>(send(ToNative(m_peerSocket),
                                           reinterpret_cast<const char*>(frame),
                                           static_cast<int>(total), sendFlags));
    if (sent == static_cast<int>(total)) {
        ++m_packetsSent;
        return true;
    }
    return false;
}

void SoulTradeNet::HandlePacket(PacketType type, const uint8_t* payload, uint16_t len) {
    switch (type) {
        case PacketType::MultiSioSlot:
            if (len == 16) {
                std::memcpy(m_peerSioSlot.data(), payload, 16);
                m_hasPeerSioSlot = true;
            }
            break;
        case PacketType::DirectOffer:
            if (len >= 2 && IsTradeableSoul(payload[0], payload[1])) {
                m_peerOffer.valid = true;
                m_peerOffer.soulType = payload[0];
                m_peerOffer.soulId = payload[1];
                m_peerOffer.confirmed = false;
                m_localOffer.confirmed = false;
                m_pendingTradeCommit = false;
                m_statusMessage = "Received soul offer from peer";
            }
            break;
        case PacketType::DirectAccept:
            if (m_peerOffer.valid) {
                m_peerOffer.confirmed = true;
                if (m_localOffer.valid && m_localOffer.confirmed) {
                    m_pendingTradeCommit = true;
                }
                m_statusMessage = "Peer confirmed trade";
            }
            break;
        case PacketType::DirectCancel:
            m_peerOffer = SoulOffer{};
            m_localOffer.confirmed = false;
            m_pendingTradeCommit = false;
            m_statusMessage = "Peer cancelled trade offer";
            break;
    }
}

bool SoulTradeNet::SendMultiSioSlot(const std::array<uint8_t, 16>& slotBytes) {
    std::lock_guard<std::mutex> lock(m_mutex);
    return SendFramedPacket(PacketType::MultiSioSlot, slotBytes.data(), 16);
}

bool SoulTradeNet::HasPeerMultiSioSlot() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_hasPeerSioSlot;
}

std::array<uint8_t, 16> SoulTradeNet::GetPeerMultiSioSlot() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_peerSioSlot;
}

bool SoulTradeNet::IsTradeableSoul(uint8_t soulType, uint8_t soulId) {
    if (soulType >= 3 || soulId >= kSoulTypeMax[soulType]) return false;
    // Verified sKeySouls (0x084F140C, soul_trade.c:61): Blue 0, Blue 1, Blue 2 are untradeable.
    if (soulType == 1 && (soulId == 0 || soulId == 1 || soulId == 2)) return false;
    return true;
}

uint8_t SoulTradeNet::GetSoulCount(const uint8_t* ewram, size_t ewramSize,
                                   uint8_t soulType, uint8_t soulId) {
    if (!ewram || soulType >= 3 || soulId >= kSoulTypeMax[soulType]) return 0;
    const uint32_t base = SoulInvBaseOffset(soulType);
    const size_t byteOff = base + (soulId >> 1);
    if (byteOff >= ewramSize) return 0;
    const uint8_t packed = ewram[byteOff];
    return (soulId & 1u) ? static_cast<uint8_t>((packed >> 4) & 0x0Fu)
                         : static_cast<uint8_t>(packed & 0x0Fu);
}

bool SoulTradeNet::SetSoulCount(uint8_t* ewram, size_t ewramSize,
                                uint8_t soulType, uint8_t soulId, uint8_t newCount) {
    if (!ewram || soulType >= 3 || soulId >= kSoulTypeMax[soulType]) return false;
    const uint32_t base = SoulInvBaseOffset(soulType);
    const size_t byteOff = base + (soulId >> 1);
    if (byteOff >= ewramSize) return false;
    const uint8_t clamped = std::min<uint8_t>(newCount, 9);
    if (soulId & 1u) {
        ewram[byteOff] = static_cast<uint8_t>((ewram[byteOff] & 0x0Fu) | (clamped << 4));
    } else {
        ewram[byteOff] = static_cast<uint8_t>((ewram[byteOff] & 0xF0u) | clamped);
    }
    return true;
}

bool SoulTradeNet::SendDirectOffer(uint8_t soulType, uint8_t soulId) {
    if (!IsTradeableSoul(soulType, soulId)) return false;
    std::lock_guard<std::mutex> lock(m_mutex);
    if (m_state != LinkConnectionState::Connected) return false;
    const uint8_t payload[2] = {soulType, soulId};
    if (!SendFramedPacket(PacketType::DirectOffer, payload, 2)) return false;
    m_localOffer.valid = true;
    m_localOffer.soulType = soulType;
    m_localOffer.soulId = soulId;
    m_localOffer.confirmed = false;
    m_pendingTradeCommit = false;
    m_statusMessage = "Sent soul offer to peer";
    return true;
}

bool SoulTradeNet::ConfirmDirectTrade() {
    std::lock_guard<std::mutex> lock(m_mutex);
    if (m_state != LinkConnectionState::Connected || !m_localOffer.valid || !m_peerOffer.valid) {
        return false;
    }
    if (!SendFramedPacket(PacketType::DirectAccept, nullptr, 0)) return false;
    m_localOffer.confirmed = true;
    if (m_peerOffer.confirmed) {
        m_pendingTradeCommit = true;
    }
    m_statusMessage = m_pendingTradeCommit ? "Both confirmed — executing swap!" : "Waiting for peer confirmation...";
    return true;
}

void SoulTradeNet::CancelDirectTrade() {
    std::lock_guard<std::mutex> lock(m_mutex);
    if (m_state == LinkConnectionState::Connected) {
        SendFramedPacket(PacketType::DirectCancel, nullptr, 0);
    }
    m_localOffer = SoulOffer{};
    m_peerOffer = SoulOffer{};
    m_pendingTradeCommit = false;
    m_statusMessage = "Trade cancelled";
}

void SoulTradeNet::TryCommitDirectTrade(uint8_t* ewram, size_t ewramSize) {
    if (!m_pendingTradeCommit || !ewram || ewramSize < Ewram::EWRAM_STRUCT_END) return;
    if (!m_localOffer.valid || !m_peerOffer.valid ||
        !IsTradeableSoul(m_localOffer.soulType, m_localOffer.soulId) ||
        !IsTradeableSoul(m_peerOffer.soulType, m_peerOffer.soulId)) {
        m_pendingTradeCommit = false;
        return;
    }

    const uint8_t ownedOut = GetSoulCount(ewram, ewramSize, m_localOffer.soulType, m_localOffer.soulId);
    const uint8_t ownedIn = GetSoulCount(ewram, ewramSize, m_peerOffer.soulType, m_peerOffer.soulId);
    if (ownedOut == 0) {
        m_statusMessage = "Trade aborted: offered soul no longer owned";
        m_pendingTradeCommit = false;
        return;
    }

    SetSoulCount(ewram, ewramSize, m_localOffer.soulType, m_localOffer.soulId, static_cast<uint8_t>(ownedOut - 1));
    SetSoulCount(ewram, ewramSize, m_peerOffer.soulType, m_peerOffer.soulId,
                 static_cast<uint8_t>(std::min<int>(9, ownedIn + 1)));

    ++m_completedDirectTrades;
    m_localOffer = SoulOffer{};
    m_peerOffer = SoulOffer{};
    m_pendingTradeCommit = false;
    m_statusMessage = "Direct Soul Trade completed!";
}

void SoulTradeNet::SyncGuestFrame(const GuestLinkAccess& linkAccess,
                                  uint8_t* ewram, size_t ewramSize) {
    if (!m_config.enableSoulTradeNet) return;

    PollNetwork();

    std::lock_guard<std::mutex> lock(m_mutex);
    if (m_state != LinkConnectionState::Connected) return;

    // 1. Commit pending Direct Overlay Soul Trade safely on frame boundary.
    if (m_pendingTradeCommit) {
        TryCommitDirectTrade(ewram, ewramSize);
    }

    // 2. Native GBA Multi-SIO Link Bridge (agb_multi_sio_sync.c):
    //    Only mirror SIO link registers when the link layer is active or inside Soul Trade mode.
    const bool inSoulTradeMode =
        (ewram && ewramSize > Ewram::GAME_MODE &&
         ewram[Ewram::GAME_MODE] == static_cast<uint8_t>(TopGameMode::SoulTradeMenu));

    if (!linkAccess.readIwram || !linkAccess.writeIwram) return;

    uint8_t linkActive = 0;
    linkAccess.readIwram(Iwram::LINK_FRAME_STATE + Iwram::LINK_ACTIVE_OFF, &linkActive, 1);
    if (!inSoulTradeMode && linkActive == 0) return;

    // Read local outgoing 16-byte slot (sLinkFrameState.packetSlots[0]) and send to peer.
    std::array<uint8_t, 16> localSlot{};
    linkAccess.readIwram(Iwram::LINK_FRAME_STATE, localSlot.data(), 16);
    SendFramedPacket(PacketType::MultiSioSlot, localSlot.data(), 16);

    // Populate REG_SIOCNT (0x04000128) so MultiSioSyncGetId() returns 0 (Host) or 1 (Client).
    // Bit 2: si (0=parent, 1=child), Bit 3: sd=1 (all ready), Bits 4..5: id (0 or 1), Bits 12..13: mode=2 (Multi).
    if (linkAccess.writeIo16) {
        const uint16_t sioCnt = m_isHost ? 0x2008u : 0x201Cu;
        linkAccess.writeIo16(0x128u, sioCnt);
    }

    // Write packetSlots[1] (Parent/Host) and packetSlots[2] (Child/Client).
    if (m_hasPeerSioSlot) {
        const auto& slotParent = m_isHost ? localSlot : m_peerSioSlot;
        const auto& slotChild  = m_isHost ? m_peerSioSlot : localSlot;
        linkAccess.writeIwram(Iwram::LINK_FRAME_STATE + 0x10u, slotParent.data(), 16);
        linkAccess.writeIwram(Iwram::LINK_FRAME_STATE + 0x20u, slotChild.data(), 16);

        // Update sMultiSioSyncState header fields (0x03005190..0x03005199).
        uint8_t syncHdr[10]{};
        syncHdr[0] = m_isHost ? 8 : 0; // isParent
        syncHdr[1] = 2;                // stage = running
        syncHdr[2] = 0x03;             // connectedMask = players 0 & 1
        syncHdr[3] = 0x03;             // receivedMask = players 0 & 1
        syncHdr[4] = 0;                // sendReady
        syncHdr[5] = 0;                // receiveReady
        syncHdr[6] = 1;                // transfersEnabled
        syncHdr[7] = 0;                // errorFlags
        syncHdr[8] = 8;                // startupFrameCounter = startup done
        syncHdr[9] = 1;                // sioInterrupted
        linkAccess.writeIwram(Iwram::MULTI_SIO_SYNC_STATE, syncHdr, sizeof(syncHdr));

        // Update sLinkFrameState.sioResultFlags:
        // receivedMask=0x3, connectedMask=0x3, startupDone=1, AND set IS_PARENT (0x80)
        // so Link_WaitForFrame() always uses VBlankIntrWait() instead of blocking on IF_SERIAL!
        uint8_t flagsBytes[4]{};
        WriteU32LE(flagsBytes, 0x00008383u);
        linkAccess.writeIwram(Iwram::LINK_FRAME_STATE + Iwram::LINK_RESULT_FLAGS_OFF, flagsBytes, 4);
    }
}

SoulTradeNetStatus SoulTradeNet::GetStatus() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    SoulTradeNetStatus s;
    s.enabled = m_config.enableSoulTradeNet;
    s.isHost = m_isHost;
    s.state = m_state;
    s.hostAddress = m_hostAddress;
    s.port = m_port;
    s.boundPort = m_boundPort;
    s.packetsSent = m_packetsSent;
    s.packetsReceived = m_packetsReceived;
    s.completedDirectTrades = m_completedDirectTrades;
    s.localOffer = m_localOffer;
    s.peerOffer = m_peerOffer;
    s.statusMessage = m_statusMessage;
    return s;
}

} // namespace aria::net
