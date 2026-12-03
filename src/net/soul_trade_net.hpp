#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <vector>

#include "config/config_system.hpp"

namespace aria::net {

enum class LinkConnectionState : uint8_t {
    Disconnected = 0,
    Listening    = 1, // Host waiting for peer
    Connecting   = 2, // Client connecting
    Connected    = 3, // Peer connected & ready
    Error        = 4,
};

struct SoulOffer {
    bool valid = false;
    uint8_t soulType = 0; // 0 = Red, 1 = Blue, 2 = Yellow
    uint8_t soulId = 0;   // 0-based soul index
    bool confirmed = false;
};

struct SoulTradeNetStatus {
    bool enabled = false;
    bool isHost = true;
    LinkConnectionState state = LinkConnectionState::Disconnected;
    std::string hostAddress;
    uint16_t port = 19890;
    uint16_t boundPort = 0;
    uint64_t packetsSent = 0;
    uint64_t packetsReceived = 0;
    uint64_t completedDirectTrades = 0;
    SoulOffer localOffer;
    SoulOffer peerOffer;
    std::string statusMessage;
};

// Abstract IWRAM/IO bridge access so SoulTradeNet works against live GBARecomp
// bus memory as well as flat test buffers.
struct GuestLinkAccess {
    std::function<void(uint32_t iwramOffset, uint8_t* dst, size_t len)> readIwram;
    std::function<void(uint32_t iwramOffset, const uint8_t* src, size_t len)> writeIwram;
    std::function<void(uint32_t ioOffset, uint16_t value)> writeIo16;
};

// Cross-platform TCP/LAN bridge for Castlevania: Aria of Sorrow Soul Trade.
// Supports both:
//   1. Native GBA Multi-SIO Link Bridge: syncs sMultiSioSyncState (0x03005190),
//      sLinkFrameState (0x03005280), and REG_SIOCNT (0x04000128) across TCP so
//      two instances using the original in-game Soul Trade menu link over LAN.
//   2. Direct Overlay Soul Trade: lets connected players select owned tradeable
//      souls (enforcing sKeySouls exclusion), exchange offers, and atomically
//      swap 4-bit soul inventory nibbles on a frame boundary.
class SoulTradeNet {
public:
    static SoulTradeNet& Get();

    SoulTradeNet();
    ~SoulTradeNet();

    SoulTradeNet(const SoulTradeNet&) = delete;
    SoulTradeNet& operator=(const SoulTradeNet&) = delete;

    void SetConfig(const config::NetworkConfig& cfg);
    const config::NetworkConfig& GetConfig() const { return m_config; }

    // Connection management (non-blocking TCP; port 0 allowed for ephemeral host tests).
    bool StartHost(uint16_t port);
    bool ConnectToHost(const std::string& host, uint16_t port);
    void Disconnect();

    // Poll non-blocking sockets (accept incoming peer, receive framed packets).
    void PollNetwork();

    // Per-frame Multi-SIO synchronization with guest IWRAM + IO + EWRAM.
    // Strictly no-op when disabled.
    void SyncGuestFrame(const GuestLinkAccess& linkAccess,
                        uint8_t* ewram, size_t ewramSize);

    // Direct Overlay Soul Trade operations.
    static bool IsTradeableSoul(uint8_t soulType, uint8_t soulId);
    static uint8_t GetSoulCount(const uint8_t* ewram, size_t ewramSize,
                                uint8_t soulType, uint8_t soulId);
    static bool SetSoulCount(uint8_t* ewram, size_t ewramSize,
                             uint8_t soulType, uint8_t soulId, uint8_t newCount);

    bool SendDirectOffer(uint8_t soulType, uint8_t soulId);
    bool ConfirmDirectTrade();
    void CancelDirectTrade();

    // Direct packet helper (also used in loopback tests).
    bool SendMultiSioSlot(const std::array<uint8_t, 16>& slotBytes);
    bool HasPeerMultiSioSlot() const;
    std::array<uint8_t, 16> GetPeerMultiSioSlot() const;

    SoulTradeNetStatus GetStatus() const;

private:
    enum class PacketType : uint8_t {
        MultiSioSlot = 1,
        DirectOffer  = 2,
        DirectAccept = 3,
        DirectCancel = 4,
    };

    bool SendFramedPacket(PacketType type, const uint8_t* payload, uint16_t len);
    void HandlePacket(PacketType type, const uint8_t* payload, uint16_t len);
    void TryCommitDirectTrade(uint8_t* ewram, size_t ewramSize);
    void CloseSocketsUnlocked();

    static bool EnsureSocketsInitialized();

    config::NetworkConfig m_config;

    mutable std::mutex m_mutex;
    uintptr_t m_listenSocket = ~static_cast<uintptr_t>(0);
    uintptr_t m_peerSocket = ~static_cast<uintptr_t>(0);
    LinkConnectionState m_state = LinkConnectionState::Disconnected;
    bool m_isHost = true;
    std::string m_hostAddress = "127.0.0.1";
    uint16_t m_port = 19890;
    uint16_t m_boundPort = 0;

    std::vector<uint8_t> m_recvBuf;
    std::array<uint8_t, 16> m_peerSioSlot{};
    bool m_hasPeerSioSlot = false;

    SoulOffer m_localOffer;
    SoulOffer m_peerOffer;
    bool m_pendingTradeCommit = false;

    uint64_t m_packetsSent = 0;
    uint64_t m_packetsReceived = 0;
    uint64_t m_completedDirectTrades = 0;
    std::string m_statusMessage = "Idle";
};

} // namespace aria::net
