#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

#include "PacketQueue.h"

using ra::bricks::PacketQueue;
using testing::ElementsAreArray;
using testing::IsEmpty;

namespace
{
std::vector<std::byte> Pattern(size_t Size, uint8_t Start = 0)
{
    std::vector<std::byte> Out(Size);
    for (size_t i = 0; i < Size; ++i) { Out[i] = static_cast<std::byte>(Start + i); }
    return Out;
}

std::vector<std::byte> Copy(std::span<const std::byte> Data) { return {Data.begin(), Data.end()}; }
} // namespace

TEST(PacketQueueTest, StartsEmpty)
{
    PacketQueue<4> Q {32};

    EXPECT_TRUE(Q.Empty());
    EXPECT_FALSE(Q.Full());
    EXPECT_EQ(Q.Size(), 0u);
    EXPECT_EQ(Q.Free(), 4u);
    EXPECT_EQ(Q.MaxPacketSize(), 32u);
    EXPECT_THAT(Q.Front(), IsEmpty());

    Q.Pop(); // nothing to drop, must be harmless
    EXPECT_TRUE(Q.Empty());
}

TEST(PacketQueueTest, PacketsComeOutInOrderAndIntact)
{
    PacketQueue<4> Q {32};
    const auto First  = Pattern(5, 0x10);
    const auto Second = Pattern(32, 0x40); // exactly one slot
    const auto Third  = Pattern(1, 0x90);

    ASSERT_TRUE(Q.Push(First));
    ASSERT_TRUE(Q.Push(Second));
    ASSERT_TRUE(Q.Push(Third));
    EXPECT_EQ(Q.Size(), 3u);
    EXPECT_EQ(Q.Free(), 1u);

    EXPECT_THAT(Copy(Q.Front()), ElementsAreArray(First));
    EXPECT_THAT(Copy(Q.Front()), ElementsAreArray(First)) << "Front must not consume";
    Q.Pop();
    EXPECT_THAT(Copy(Q.Front()), ElementsAreArray(Second));
    Q.Pop();
    EXPECT_THAT(Copy(Q.Front()), ElementsAreArray(Third));
    Q.Pop();
    EXPECT_TRUE(Q.Empty());
}

TEST(PacketQueueTest, RejectsEmptyOversizedAndWhenFull)
{
    PacketQueue<2> Q {8};

    EXPECT_FALSE(Q.Push({}));
    EXPECT_FALSE(Q.Push(Pattern(9)));
    EXPECT_TRUE(Q.Empty()) << "a rejected packet must not be queued";

    const auto A = Pattern(8, 1);
    const auto B = Pattern(3, 50);
    ASSERT_TRUE(Q.Push(A));
    ASSERT_TRUE(Q.Push(B));
    EXPECT_TRUE(Q.Full());
    EXPECT_EQ(Q.Free(), 0u);

    EXPECT_FALSE(Q.Push(Pattern(2, 99)));

    // the rejected one left no trace
    EXPECT_THAT(Copy(Q.Front()), ElementsAreArray(A));
    Q.Pop();
    EXPECT_THAT(Copy(Q.Front()), ElementsAreArray(B));
}

TEST(PacketQueueTest, FrontStaysValidWhileMorePacketsAreQueued)
{
    PacketQueue<4> Q {16};
    const auto First = Pattern(16, 7);

    ASSERT_TRUE(Q.Push(First));
    const auto Held = Q.Front();

    ASSERT_TRUE(Q.Push(Pattern(16, 100)));
    ASSERT_TRUE(Q.Push(Pattern(16, 150)));
    ASSERT_TRUE(Q.Push(Pattern(16, 200)));

    EXPECT_THAT(Copy(Held), ElementsAreArray(First));
}

TEST(PacketQueueTest, SlotsAreReusedManyTimesOver)
{
    PacketQueue<3> Q {12};

    // Keep two in the queue while cycling through the slots many times
    std::vector<std::vector<std::byte>> Expected;
    size_t Checked = 0;
    for (uint8_t i = 0; i < 50; ++i)
    {
        Expected.push_back(Pattern(1 + i % 12, i));
        ASSERT_TRUE(Q.Push(Expected.back()));

        if (Q.Size() == 3)
        {
            EXPECT_THAT(Copy(Q.Front()), ElementsAreArray(Expected[Checked])) << "packet " << Checked;
            Q.Pop();
            ++Checked;
        }
    }

    while (!Q.Empty())
    {
        EXPECT_THAT(Copy(Q.Front()), ElementsAreArray(Expected[Checked])) << "packet " << Checked;
        Q.Pop();
        ++Checked;
    }
    EXPECT_EQ(Checked, Expected.size());
}
