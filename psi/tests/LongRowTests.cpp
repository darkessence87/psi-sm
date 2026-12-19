// No transition lines in this file: the test makes hundreds of thousands of transitions.
#define PSI_SM_TRACE(x)

#include "psi/test/TestHelper.h"
#include "psi/test/psi_mock.h"

#include "psi/sm/BaseContext.h"
#include "psi/sm/BaseState.h"

#include <cstddef>
#include <string>

using namespace psi::sm;
using namespace psi::test;

namespace {

struct EvFlip {
};

struct IFlipState {
    virtual ~IFlipState() = default;
    virtual const std::string &name() const = 0;
    virtual ProcessResult react(const EvFlip &) = 0;
};

size_t g_reactions = 0;

struct FlipB;

/// Every event makes a transition to the other state of the pair.
struct FlipA : BaseState<IFlipState> {
    FlipA()
        : BaseState<IFlipState>("FlipA")
    {
    }
    ProcessResult react(const EvFlip &) override;
};

struct FlipB : BaseState<IFlipState> {
    FlipB()
        : BaseState<IFlipState>("FlipB")
    {
    }
    ProcessResult react(const EvFlip &) override
    {
        ++g_reactions;
        return transit<FlipA>();
    }
};

ProcessResult FlipA::react(const EvFlip &)
{
    ++g_reactions;
    return transit<FlipB>();
}

} // namespace

// Queued events that each make a transition: a long row of them used to overflow the stack (a few
// thousand were enough), because every transition processed the rest of the queue inside itself.
TEST(LongRowTests, long_row_of_queued_transitions_does_not_overflow_the_stack)
{
    constexpr size_t EVENTS = 200'001;

    BaseContext<IFlipState> context;
    for (size_t i = 0; i < EVENTS; ++i) {
        context.post_event(EvFlip {});
    }
    g_reactions = 0;

    context.transit<FlipA>();

    EXPECT_EQ(g_reactions, EVENTS);
    EXPECT_TRUE(dynamic_cast<FlipB *>(context.currentState().value()) != nullptr);
}
