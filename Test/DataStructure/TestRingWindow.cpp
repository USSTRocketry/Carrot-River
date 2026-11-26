#include "gtest/gtest.h"
#include "RingWindow.h"

#include <cstddef>

using namespace ra::bricks;

namespace
{
// Fill a window so that offset i holds Base + i
template <size_t Size>
void Fill(RingWindow<int, Size>& Window, int Base = 100)
{
    for (size_t i = 0; i < Size; ++i) { Window[i] = Base + static_cast<int>(i); }
}

// Test the size of the window
TEST(RingWindowTest, Capacity)
{
    EXPECT_EQ((RingWindow<int, 5>::Capacity()), 5u);
    EXPECT_EQ((RingWindow<int, 1>::Capacity()), 1u);
}

// Test that every element exists from the start and can be written and read back
TEST(RingWindowTest, IndexingBeforeAnyAdvance)
{
    RingWindow<int, 4> window;

    for (size_t i = 0; i < 4; ++i) { EXPECT_EQ(window[i], 0) << "elements start default constructed"; }

    Fill(window);
    EXPECT_EQ(window[0], 100);
    EXPECT_EQ(window[1], 101);
    EXPECT_EQ(window[2], 102);
    EXPECT_EQ(window[3], 103);
}

// Test that the const access sees what was written
TEST(RingWindowTest, ConstIndexing)
{
    RingWindow<int, 3> source;
    Fill(source);
    source.Advance(1);

    const RingWindow<int, 3>& window = source;
    EXPECT_EQ(window[0], 101);
    EXPECT_EQ(window[1], 102);
    EXPECT_EQ(window[2], 100);
}

// Test that offsets wrap modulo the size
TEST(RingWindowTest, OffsetsWrap)
{
    RingWindow<int, 4> window;
    Fill(window);
    window.Advance(3);

    EXPECT_EQ(window[0], 103);
    EXPECT_EQ(window[1], 100);
    EXPECT_EQ(window[4], window[0]);
    EXPECT_EQ(window[5], window[1]);
    EXPECT_EQ(&window[9], &window[1]);

    window[6] = 7; // same element as offset 2
    EXPECT_EQ(window[2], 7);
}

// Test moving the start forward
TEST(RingWindowTest, AdvanceMovesTheStart)
{
    RingWindow<int, 4> window;
    Fill(window);

    window.Advance(1);
    EXPECT_EQ(window[0], 101);
    EXPECT_EQ(window[3], 100);

    window.Advance(2);
    EXPECT_EQ(window[0], 103);
    EXPECT_EQ(window[1], 100);
}

// Test that advancing by nothing changes nothing
TEST(RingWindowTest, AdvanceByZero)
{
    RingWindow<int, 4> window;
    Fill(window);

    window.Advance(0);
    for (size_t i = 0; i < 4; ++i) { EXPECT_EQ(window[i], 100 + static_cast<int>(i)); }
}

// Test that advancing by the whole size comes back to the same start
TEST(RingWindowTest, AdvanceBySize)
{
    RingWindow<int, 4> window;
    Fill(window);
    window.Advance(2);

    window.Advance(4);
    EXPECT_EQ(window[0], 102);
    EXPECT_EQ(window[1], 103);
    EXPECT_EQ(window[2], 100);
    EXPECT_EQ(window[3], 101);
}

// Test that advancing by more than the size wraps
TEST(RingWindowTest, AdvanceByMoreThanSize)
{
    RingWindow<int, 4> window;
    Fill(window);

    window.Advance(6); // 6 % 4 == 2
    EXPECT_EQ(window[0], 102);
    EXPECT_EQ(window[1], 103);

    window.Advance(1000); // 1000 % 4 == 0
    EXPECT_EQ(window[0], 102);
}

// Test that the elements an Advance passed are still there, at the end of the window
TEST(RingWindowTest, PassedElementsStayReadable)
{
    RingWindow<int, 5> window;
    Fill(window);

    window.Advance(3);

    // what was at offsets 0..2 is now at Size - n .. Size - 1
    EXPECT_EQ(window[2], 100);
    EXPECT_EQ(window[3], 101);
    EXPECT_EQ(window[4], 102);
    // and what was behind them has moved to the front
    EXPECT_EQ(window[0], 103);
    EXPECT_EQ(window[1], 104);
}

// Test that advancing by the whole size keeps every element readable, at its old offset
TEST(RingWindowTest, AdvanceBySizeKeepsEverything)
{
    RingWindow<int, 3> window;
    Fill(window);

    window.Advance(3);
    for (size_t i = 0; i < 3; ++i) { EXPECT_EQ(window[i], 100 + static_cast<int>(i)); }
}

// Test that the passed elements are only lost when the caller overwrites them
TEST(RingWindowTest, PassedElementsAreReplacedOnlyByTheCaller)
{
    RingWindow<int, 4> window;
    Fill(window);
    window.Advance(2);

    window[2] = 7; // the first passed element's slot, now the next to be used
    EXPECT_EQ(window[2], 7);
    EXPECT_EQ(window[3], 101) << "the other passed element is untouched";
}

// Test that Reset puts the start back and leaves the values alone
TEST(RingWindowTest, ResetMovesTheStartBackOnly)
{
    RingWindow<int, 4> window;
    Fill(window);
    window.Advance(3);
    EXPECT_EQ(window[0], 103);

    window.Reset();
    for (size_t i = 0; i < 4; ++i) { EXPECT_EQ(window[i], 100 + static_cast<int>(i)); }

    window.Reset(); // already there
    EXPECT_EQ(window[0], 100);
}

// Test the smallest window
TEST(RingWindowTest, SingleElement)
{
    RingWindow<int, 1> window;
    window[0] = 5;

    window.Advance(3);
    EXPECT_EQ(window[0], 5);
    EXPECT_EQ(&window[7], &window[0]);
}

// Test a window of a type with its own state, the way a receive window would use one
TEST(RingWindowTest, ElementsHoldTheirOwnFlag)
{
    struct Slot
    {
        int Payload  = 0;
        bool Present = false;
    };
    RingWindow<Slot, 4> window;

    window[2] = {.Payload = 9, .Present = true}; // arrived out of order
    window.Advance(1);
    EXPECT_TRUE(window[1].Present);
    EXPECT_EQ(window[1].Payload, 9);
    EXPECT_FALSE(window[0].Present);
}
} // namespace
