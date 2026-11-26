/**
 * @file PacketQueue.h
 * @brief FIFO of byte packets that never allocates after construction.
 *
 * The bytes live in one block of Depth equal slots, allocated in the constructor. The order
 * is kept by a CircularBuffer of small {slot, size} entries, so queueing a packet is
 * one copy into its slot and the packet is read in place until it is popped.
 */

#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>

#include "DataStructure/Buffer/CircularBuffer.h"

namespace ra::bricks
{
template <uint32_t Depth>
class PacketQueue
{
public:
    /** @param MaxPacketSize Largest packet Push() accepts; fixes the size of every slot. */
    explicit PacketQueue(size_t MaxPacketSize) :
        m_SlotSize(MaxPacketSize), m_Storage(std::make_unique<std::byte[]>(MaxPacketSize * Depth))
    {
    }

    bool Empty() const { return m_Entries.Empty(); }
    bool Full() const { return m_Entries.Full(); }
    size_t Size() const { return m_Entries.Size(); }
    size_t Free() const { return Depth - m_Entries.Size(); }
    size_t MaxPacketSize() const { return m_SlotSize; }

    /**
     * @brief Copy a packet in. False, and nothing queued, if it is empty, too large or there is no room.
     * @param Bulk Remembered with the packet, see FrontBulk().
     */
    bool Push(std::span<const std::byte> Packet, bool Bulk = false)
    {
        if (Packet.empty() || Packet.size() > m_SlotSize || Full()) { return false; }

        std::copy(Packet.begin(), Packet.end(), m_Storage.get() + m_NextSlot * m_SlotSize);
        m_Entries.Queue(Entry {.Slot = m_NextSlot, .Size = Packet.size(), .Bulk = Bulk});

        // Packets leave in the order they came, so slots are simply used in rotation
        m_NextSlot = (m_NextSlot + 1) % Depth;
        return true;
    }

    /** @brief The oldest packet, empty if there is none. Valid until Pop(). */
    std::span<const std::byte> Front()
    {
        const auto Oldest = m_Entries.Peek();
        if (!Oldest.has_value()) { return {}; }

        const Entry& E = Oldest->get();
        return {m_Storage.get() + E.Slot * m_SlotSize, E.Size};
    }

    /** @brief The oldest packet was pushed as bulk. False if there is none. */
    bool FrontBulk()
    {
        const auto Oldest = m_Entries.Peek();
        return Oldest.has_value() && Oldest->get().Bulk;
    }

    /** @brief Drop the oldest packet. */
    void Pop() { m_Entries.Discard(); }

private:
    struct Entry
    {
        size_t Slot = 0;
        size_t Size = 0;
        bool Bulk   = false;
    };

private:
    size_t m_SlotSize;
    std::unique_ptr<std::byte[]> m_Storage; // Depth slots of m_SlotSize bytes, allocated once
    CircularBuffer<Entry, Depth> m_Entries {};
    size_t m_NextSlot = 0;
};
} // namespace ra::bricks
