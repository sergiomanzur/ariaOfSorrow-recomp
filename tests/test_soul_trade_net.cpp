#undef NDEBUG
#include <array>
#include <cassert>
#include <chrono>
#include <cstring>
#include <iostream>
#include <thread>
#include <vector>

#include "net/soul_trade_net.hpp"
#include "symbols/cvaos_symbols.hpp"

int main() {
    std::cout << "Running SoulTradeNetTest (TCP/LAN Multi-SIO & Direct Soul Trade)...\n";
    using namespace aria::net;
    using namespace aria::symbols::cvaos_us;

    // 1. Key-soul exclusion (verified sKeySouls @ 0x084F140C: Blue 0, 1, 2)
    assert(!SoulTradeNet::IsTradeableSoul(1, 0));
    assert(!SoulTradeNet::IsTradeableSoul(1, 1));
    assert(!SoulTradeNet::IsTradeableSoul(1, 2));
    assert(SoulTradeNet::IsTradeableSoul(0, 2));  // Red soul (Bat)
    assert(SoulTradeNet::IsTradeableSoul(1, 5));  // Blue soul (Witch)
    assert(SoulTradeNet::IsTradeableSoul(2, 10)); // Yellow soul

    // 2. Nibble-packed EWRAM soul inventory read/write
    std::vector<uint8_t> ewramHost(aria::symbols::EWRAM_SIZE, 0);
    std::vector<uint8_t> ewramClient(aria::symbols::EWRAM_SIZE, 0);
    assert(SoulTradeNet::SetSoulCount(ewramHost.data(), ewramHost.size(), 0, 2, 3));   // Host owns 3 of Red #2
    assert(SoulTradeNet::SetSoulCount(ewramHost.data(), ewramHost.size(), 0, 3, 5));   // Adjacent odd nibble Red #3
    assert(SoulTradeNet::GetSoulCount(ewramHost.data(), ewramHost.size(), 0, 2) == 3);
    assert(SoulTradeNet::GetSoulCount(ewramHost.data(), ewramHost.size(), 0, 3) == 5);
    assert(SoulTradeNet::SetSoulCount(ewramClient.data(), ewramClient.size(), 2, 10, 2)); // Client owns 2 of Yellow #10

    // 3. Live localhost TCP loopback between Host (Player 0) and Client (Player 1)
    SoulTradeNet host;
    SoulTradeNet client;

    aria::config::NetworkConfig hostCfg;
    hostCfg.enableSoulTradeNet = true;
    hostCfg.isHost = true;
    host.SetConfig(hostCfg);

    aria::config::NetworkConfig clientCfg;
    clientCfg.enableSoulTradeNet = true;
    clientCfg.isHost = false;
    clientCfg.hostAddress = "127.0.0.1";
    client.SetConfig(clientCfg);

    assert(host.StartHost(0)); // Ephemeral port
    const uint16_t port = host.GetStatus().boundPort;
    assert(port > 0);
    assert(client.ConnectToHost("127.0.0.1", port));

    // Poll until TCP handshake completes
    for (int i = 0; i < 100; ++i) {
        host.PollNetwork();
        client.PollNetwork();
        if (host.GetStatus().state == LinkConnectionState::Connected &&
            client.GetStatus().state == LinkConnectionState::Connected) {
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    assert(host.GetStatus().state == LinkConnectionState::Connected);
    assert(client.GetStatus().state == LinkConnectionState::Connected);

    // 4. Native GBA Multi-SIO Link Bridge: exchange 16-byte LinkFrameSlots over TCP
    std::vector<uint8_t> iwramHost(aria::symbols::IWRAM_SIZE, 0);
    std::vector<uint8_t> iwramClient(aria::symbols::IWRAM_SIZE, 0);
    uint16_t hostSioCnt = 0;
    uint16_t clientSioCnt = 0;

    // Mark both in Soul Trade mode with active marker 0x0A2C + SoulTradePacket payload
    ewramHost[Ewram::GAME_MODE] = static_cast<uint8_t>(TopGameMode::SoulTradeMenu);
    ewramClient[Ewram::GAME_MODE] = static_cast<uint8_t>(TopGameMode::SoulTradeMenu);
    iwramHost[Iwram::LINK_FRAME_STATE + Iwram::LINK_ACTIVE_OFF] = 1;
    iwramClient[Iwram::LINK_FRAME_STATE + Iwram::LINK_ACTIVE_OFF] = 1;

    // Host outgoing slot 0: marker 0x0A2C + tag 0x0D + custom byte 0xA1
    iwramHost[Iwram::LINK_FRAME_STATE + 0] = 0x2C;
    iwramHost[Iwram::LINK_FRAME_STATE + 1] = 0x0A;
    iwramHost[Iwram::LINK_FRAME_STATE + 2] = 0xA1;
    iwramHost[Iwram::LINK_FRAME_STATE + 5] = 0x0D;

    // Client outgoing slot 0: marker 0x0A2C + tag 0x0D + custom byte 0xB2
    iwramClient[Iwram::LINK_FRAME_STATE + 0] = 0x2C;
    iwramClient[Iwram::LINK_FRAME_STATE + 1] = 0x0A;
    iwramClient[Iwram::LINK_FRAME_STATE + 2] = 0xB2;
    iwramClient[Iwram::LINK_FRAME_STATE + 5] = 0x0D;

    auto makeAccess = [](std::vector<uint8_t>& iwram, uint16_t& sioCntOut) {
        GuestLinkAccess acc;
        acc.readIwram = [&iwram](uint32_t off, uint8_t* dst, size_t len) {
            std::memcpy(dst, iwram.data() + off, len);
        };
        acc.writeIwram = [&iwram](uint32_t off, const uint8_t* src, size_t len) {
            std::memcpy(iwram.data() + off, src, len);
        };
        acc.writeIo16 = [&sioCntOut](uint32_t ioOff, uint16_t v) {
            if (ioOff == 0x128u) sioCntOut = v;
        };
        return acc;
    };

    auto hostAcc = makeAccess(iwramHost, hostSioCnt);
    auto clientAcc = makeAccess(iwramClient, clientSioCnt);

    for (int tick = 0; tick < 25; ++tick) {
        host.SyncGuestFrame(hostAcc, ewramHost.data(), ewramHost.size());
        client.SyncGuestFrame(clientAcc, ewramClient.data(), ewramClient.size());
        if (host.HasPeerMultiSioSlot() && client.HasPeerMultiSioSlot()) {
            // One more sync tick writes received peer slots into IWRAM
            host.SyncGuestFrame(hostAcc, ewramHost.data(), ewramHost.size());
            client.SyncGuestFrame(clientAcc, ewramClient.data(), ewramClient.size());
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }

    assert(host.HasPeerMultiSioSlot());
    assert(client.HasPeerMultiSioSlot());
    // Host REG_SIOCNT ID bits (4..5) == 0, Client == 1
    assert(((hostSioCnt >> 4) & 3) == 0);
    assert(((clientSioCnt >> 4) & 3) == 1);
    // Host sees Client payload (0xB2) in packetSlots[2] (+0x22)
    assert(iwramHost[Iwram::LINK_FRAME_STATE + 0x20] == 0x2C);
    assert(iwramHost[Iwram::LINK_FRAME_STATE + 0x21] == 0x0A);
    assert(iwramHost[Iwram::LINK_FRAME_STATE + 0x22] == 0xB2);
    // Client sees Host payload (0xA1) in packetSlots[1] (+0x12)
    assert(iwramClient[Iwram::LINK_FRAME_STATE + 0x10] == 0x2C);
    assert(iwramClient[Iwram::LINK_FRAME_STATE + 0x11] == 0x0A);
    assert(iwramClient[Iwram::LINK_FRAME_STATE + 0x12] == 0xA1);
    // Link_IsResultValid & Link_ReceivedFromAll flags verified (0x8383)
    uint32_t hostFlags = 0, clientFlags = 0;
    std::memcpy(&hostFlags, iwramHost.data() + Iwram::LINK_FRAME_STATE + Iwram::LINK_RESULT_FLAGS_OFF, 4);
    std::memcpy(&clientFlags, iwramClient.data() + Iwram::LINK_FRAME_STATE + Iwram::LINK_RESULT_FLAGS_OFF, 4);
    assert(hostFlags == 0x00008383u);
    assert(clientFlags == 0x00008383u);

    // 5. Direct Overlay Soul Trade: Host trades Red #2 <-> Client trades Yellow #10
    assert(host.SendDirectOffer(0, 2));
    assert(client.SendDirectOffer(2, 10));
    for (int i = 0; i < 40; ++i) {
        host.PollNetwork();
        client.PollNetwork();
        if (host.GetStatus().peerOffer.valid && client.GetStatus().peerOffer.valid) break;
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    assert(host.GetStatus().peerOffer.valid && host.GetStatus().peerOffer.soulType == 2 && host.GetStatus().peerOffer.soulId == 10);
    assert(client.GetStatus().peerOffer.valid && client.GetStatus().peerOffer.soulType == 0 && client.GetStatus().peerOffer.soulId == 2);

    assert(host.ConfirmDirectTrade());
    assert(client.ConfirmDirectTrade());
    for (int i = 0; i < 40; ++i) {
        host.SyncGuestFrame(hostAcc, ewramHost.data(), ewramHost.size());
        client.SyncGuestFrame(clientAcc, ewramClient.data(), ewramClient.size());
        if (host.GetStatus().completedDirectTrades == 1 && client.GetStatus().completedDirectTrades == 1) break;
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    assert(host.GetStatus().completedDirectTrades == 1);
    assert(client.GetStatus().completedDirectTrades == 1);

    // Verify atomic nibble swaps!
    assert(SoulTradeNet::GetSoulCount(ewramHost.data(), ewramHost.size(), 0, 2) == 2);   // 3 - 1
    assert(SoulTradeNet::GetSoulCount(ewramHost.data(), ewramHost.size(), 0, 3) == 5);   // adjacent nibble untouched!
    assert(SoulTradeNet::GetSoulCount(ewramHost.data(), ewramHost.size(), 2, 10) == 1);  // 0 + 1
    assert(SoulTradeNet::GetSoulCount(ewramClient.data(), ewramClient.size(), 2, 10) == 1); // 2 - 1
    assert(SoulTradeNet::GetSoulCount(ewramClient.data(), ewramClient.size(), 0, 2) == 1);  // 0 + 1

    host.Disconnect();
    client.Disconnect();
    std::cout << "All SoulTradeNetTest assertions passed!\n";
    return 0;
}
