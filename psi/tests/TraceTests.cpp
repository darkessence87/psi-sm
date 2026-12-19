#include <sstream>
#include <string>
#include <vector>

// The line about a transition goes where the program sends it: PSI_SM_TRACE is defined before the
// library header.
namespace sm_trace_tests {
inline std::vector<std::string> &lines()
{
    static std::vector<std::string> storage;
    return storage;
}
} // namespace sm_trace_tests

#define PSI_SM_TRACE(x)                                                                                                \
    do {                                                                                                               \
        std::ostringstream traceStream;                                                                                \
        traceStream << x;                                                                                              \
        sm_trace_tests::lines().push_back(traceStream.str());                                                          \
    } while (0)

#include "psi/test/TestHelper.h"
#include "psi/test/psi_mock.h"

#include "psi/sm/BaseContext.h"
#include "psi/sm/BaseState.h"

using namespace psi::sm;
using namespace psi::test;

namespace {

struct EvGo {
};

struct ITraceState {
    virtual ~ITraceState() = default;
    virtual const std::string &name() const = 0;
    virtual ProcessResult react(const EvGo &) = 0;
};

struct Second : BaseState<ITraceState> {
    Second()
        : BaseState<ITraceState>("A state with a name too long for a small buffer")
    {
    }
    ProcessResult react(const EvGo &) override
    {
        return discard_event();
    }
};

struct First : BaseState<ITraceState> {
    First()
        : BaseState<ITraceState>("First")
    {
    }
    ProcessResult react(const EvGo &) override
    {
        return transit<Second>();
    }
};

} // namespace

TEST(TraceTests, transition_lines_go_to_the_program_s_macro)
{
    sm_trace_tests::lines().clear();
    BaseContext<ITraceState> context;
    context.transit<First>();
    context.process_event(EvGo {});
    context.process_event(EvGo {}); // discarded: no line
    context.transit<First>();

    const std::vector<std::string> expected = {"[First] Initialize state",
                                               "[First] => [A state with a name too long for a small buffer] transition",
                                               "[A state with a name too long for a small buffer] => [First] transition"};
    EXPECT_EQ(sm_trace_tests::lines(), expected);
    EXPECT_EQ(context.currentState().value()->name(), std::string("First"));
}
