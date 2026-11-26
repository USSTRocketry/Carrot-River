#pragma once

#include <array>
#include <cstddef>

namespace ra::bricks
{
/**
 * @brief Fixed ring of exactly Size elements with a start that moves forward.
 *
 * A window over a sequence, for the case where slots are filled out of order: element Offset of
 * the window is the one Offset places after the start, and the window can be slid forward as the
 * front of the sequence is finished with. All Size elements always exist (they are default
 * constructed with the window) and nothing is ever added or removed, so unlike CircularBuffer
 * there is no notion of "present": a caller that needs one keeps its own flag in T.
 *
 * Advance() never clears or destroys anything. After Advance(n), with n <= Size, the n elements
 * just passed are still readable, at offsets Size - n .. Size - 1, until the caller overwrites
 * them. That lets a caller slide the window first and read what it slid over afterwards.
 *
 * Suits, for example, the receive window of a selective repeat protocol: frames arrive in any
 * order, each is stored at its offset from the next expected one, and the window slides as the
 * gap in front of it fills.
 *
 * @tparam T     Type of the elements. Must be default constructible.
 * @tparam Size  Number of elements, and so the number of offsets before they wrap. Must be above 0.
 */
template <typename T, size_t Size>
class RingWindow
{
    static_assert(Size > 0, "A window needs at least one element");

public:
    /**
     * @brief Gives access to an element by its offset from the start of the window.
     *
     * @param Offset Places after the start. Offsets wrap: Offset and Offset + Size are the same element.
     * @return Reference to the element at (start + Offset) % Size.
     */
    T& operator[](size_t Offset) { return m_Elements[Index(Offset)]; }
    /** @brief Same as above, for a window that must not be modified. */
    const T& operator[](size_t Offset) const { return m_Elements[Index(Offset)]; }

    /**
     * @brief Moves the start forward.
     *
     * No element is touched. What was at offset Count is now at offset 0, and the Count elements
     * that were at offsets 0 .. Count - 1 are now at Size - Count .. Size - 1 with their values
     * intact (see the class comment). Moving by Size or more wraps, and ends up where Count % Size does.
     *
     * @param Count Places to move the start by.
     */
    void Advance(size_t Count) { m_Start = Index(Count); }

    /** @brief Moves the start back to the first element. The elements are untouched. */
    void Reset() { m_Start = 0; }

    /** @brief The number of elements, and of offsets before they wrap. */
    static constexpr size_t Capacity() { return Size; }

private:
    size_t Index(size_t Offset) const { return (m_Start + Offset % Size) % Size; }

private:
    std::array<T, Size> m_Elements {};
    size_t m_Start = 0;
};
} // namespace ra::bricks
