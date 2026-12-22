#include <circle/net/in.h>
#include <circle/net/netconfig.h>
#include <circle/net/netsubsystem.h>
#include <circle/net/socket.h>
#include <circle/sched/scheduler.h>
#include <circle/sched/task.h>
#include <stdint.h>
#include <stddef.h>
#include <string.h>

namespace {
constexpr unsigned RingBytes = 8192;
constexpr unsigned PacketBytes = 1536;

struct SocketSlot
{
    CSocket *listener = nullptr;
    CSocket *connection = nullptr;
    uint8_t registers[48] = {};
    uint8_t receive[RingBytes] = {};
    uint8_t transmit[RingBytes] = {};
    uint16_t loaded = 0;
    uint16_t consumed = 0;
    uint16_t sent = 0;
    uint32_t generation = 0;
    uint8_t state = 0;
};

SocketSlot slots[8];
uint8_t common[64] = {};

unsigned word(const uint8_t *p)
{
    return (unsigned(p[0]) << 8) | p[1];
}

void put_word(uint8_t *p, unsigned value)
{
    p[0] = uint8_t(value >> 8);
    p[1] = uint8_t(value);
}

bool udp(const SocketSlot &slot)
{
    return (slot.registers[0] & 15u) == 2;
}

void close(SocketSlot &slot)
{
    ++slot.generation;
    delete slot.connection;
    delete slot.listener;
    slot.connection = slot.listener = nullptr;
    slot.state = 0;
    slot.loaded = slot.consumed = slot.sent = 0;
    slot.registers[2] = 0;
    put_word(slot.registers + 0x24, 0);
    put_word(slot.registers + 0x28, 0);
}

class OutgoingConnection final : public CTask
{
public:
    explicit OutgoingConnection(SocketSlot &slot)
        : CTask(TASK_STACK_SIZE, true), slot(slot), generation(slot.generation),
          peer(slot.registers + 0x0c), port(word(slot.registers + 0x10)) {}

    void Run() override
    {
        auto *socket = new CSocket(CNetSubSystem::Get(), IPPROTO_TCP);
        const bool ok = socket->Connect(peer, port) == 0;
        if (generation == slot.generation && ok) {
            slot.connection = socket;
            slot.state = 0x17;
        } else {
            if (generation == slot.generation) slot.state = 0;
            delete socket;
        }
    }

private:
    SocketSlot &slot;
    uint32_t generation;
    CIPAddress peer;
    unsigned port;
};

void ring_write(uint8_t *ring, uint16_t offset, const uint8_t *data, size_t size)
{
    while (size--) ring[offset++ % RingBytes] = *data++;
}

void ring_read(const uint8_t *ring, uint16_t offset, uint8_t *data, size_t size)
{
    while (size--) *data++ = ring[offset++ % RingBytes];
}

void poll_socket(SocketSlot &slot)
{
    if (slot.state == 0x14 && slot.listener && slot.listener->GetStatus().bRxReady) {
        CIPAddress peer;
        u16 port;
        slot.connection = slot.listener->Accept(&peer, &port);
        if (slot.connection) {
            memcpy(slot.registers + 0x0c, peer.Get(), 4);
            put_word(slot.registers + 0x10, port);
            slot.state = 0x17;
        }
    }
    if (!slot.connection || RingBytes - uint16_t(slot.loaded - slot.consumed) < PacketBytes + 8)
        return;

    uint8_t packet[PacketBytes];
    CIPAddress peer;
    u16 port = 0;
    const bool datagram = udp(slot);
    int size = datagram
        ? slot.connection->ReceiveFrom(packet, sizeof packet, MSG_DONTWAIT, &peer, &port)
        : slot.connection->Receive(packet, sizeof packet, MSG_DONTWAIT);
    if (size <= 0) {
        if (size < 0 && !datagram) slot.state = 0x1c;
        return;
    }
    if (datagram) {
        uint8_t header[8];
        memcpy(header, peer.Get(), 4);
        put_word(header + 4, port);
        put_word(header + 6, unsigned(size));
        ring_write(slot.receive, slot.loaded, header, sizeof header);
        slot.loaded += sizeof header;
    }
    ring_write(slot.receive, slot.loaded, packet, size);
    slot.loaded += size;
}

bool run_command(SocketSlot &slot, uint8_t command)
{
    auto *network = CNetSubSystem::Get();
    switch (command) {
    case 0x10: // CLOSE
    case 0x08: // DISCON
        close(slot);
        return true;
    case 0x01: // OPEN
        close(slot);
        if (udp(slot)) {
            slot.connection = new CSocket(network, IPPROTO_UDP);
            if (slot.connection->Bind(word(slot.registers + 4)) < 0) {
                close(slot);
                return false;
            }
            if ((slot.registers[0] & 0x80) &&
                slot.connection->SetOptionAddMembership(CIPAddress(slot.registers + 0x0c)) < 0) {
                close(slot);
                return false;
            }
            slot.state = 0x22;
        } else {
            slot.state = 0x13;
        }
        return true;
    case 0x02: // LISTEN
        slot.listener = new CSocket(network, IPPROTO_TCP);
        if (slot.listener->Bind(word(slot.registers + 4)) < 0 || slot.listener->Listen(2) < 0) {
            close(slot);
            return false;
        }
        slot.state = 0x14;
        return true;
    case 0x04: // CONNECT
        slot.state = 0x15;
        (new OutgoingConnection(slot))->Start();
        return true;
    case 0x20: { // SEND
        const uint16_t end = uint16_t(word(slot.registers + 0x24));
        const unsigned size = uint16_t(end - slot.sent);
        if (!slot.connection || !size || size > RingBytes) return false;
        uint8_t packet[RingBytes];
        ring_read(slot.transmit, slot.sent, packet, size);
        int result = udp(slot)
            ? slot.connection->SendTo(packet, size, MSG_DONTWAIT,
                CIPAddress(slot.registers + 0x0c), word(slot.registers + 0x10))
            : slot.connection->Send(packet, size, MSG_DONTWAIT);
        slot.sent = end;
        slot.registers[2] |= result == int(size) ? 0x10 : 0x08;
        return true;
    }
    case 0x40: // RECV
        slot.consumed = uint16_t(word(slot.registers + 0x28));
        return true;
    default:
        return false;
    }
}
}

// The shared Endpoint control code uses socket register operations. Keep that
// interface on Pi 3B+, with the actual connections owned by Circle's TCP/IP stack.
extern "C" bool endpoint_lan_transfer(void *, uint16_t address, uint8_t block,
                                       bool write, uint8_t *data, size_t size)
{
    if (block == 0) {
        if (size > sizeof common || size_t(address) + size > sizeof common) return false;
        if (write) {
            memcpy(common + address, data, size);
            if (address == 15 && size == 4) CNetSubSystem::Get()->GetConfig()->SetIPAddress(data);
            if (address == 0) common[0] = 0;
        } else {
            common[0x39] = 4;
            common[0x2e] = CNetSubSystem::Get()->IsRunning() ? 7 : 0;
            memcpy(data, common + address, size);
        }
        return true;
    }

    const unsigned index = (block - 1u) / 4u;
    if (index >= 8) return false;
    auto &slot = slots[index];
    switch ((block - 1u) % 4u) {
    case 0:
        if (size_t(address) + size > sizeof slot.registers) return false;
        if (write) {
            if (address == 1 && size == 1) return run_command(slot, *data);
            if (address == 2 && size == 1) slot.registers[2] &= uint8_t(~*data);
            else memcpy(slot.registers + address, data, size);
        } else {
            if (address == 3 || address == 0x26) poll_socket(slot);
            slot.registers[3] = slot.state;
            put_word(slot.registers + 0x20, RingBytes - uint16_t(word(slot.registers + 0x24) - slot.sent));
            put_word(slot.registers + 0x26, uint16_t(slot.loaded - slot.consumed));
            memcpy(data, slot.registers + address, size);
        }
        return true;
    case 1:
        if (!write || size > RingBytes) return false;
        ring_write(slot.transmit, address, data, size);
        return true;
    case 2:
        if (write || size > RingBytes) return false;
        ring_read(slot.receive, address, data, size);
        return true;
    default:
        return false;
    }
}

extern "C" void endpoint_lan_yield()
{
    CScheduler::Get()->Yield();
}
