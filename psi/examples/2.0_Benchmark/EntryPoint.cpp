// Speed of psi-sm: what an event, a transition and a queued event cost.
// The results go to stderr: every transition writes a line (a TRACE record of psi-logger, or a line
// in std::cout without it), so run it as
//   PSI_EXAMPLE_2.0_Sm_Benchmark > NUL          (Windows)
//   PSI_EXAMPLE_2.0_Sm_Benchmark > /dev/null    (Linux)
// Built with PSI_SM_BENCH_NO_TRACE defined (PSI_EXAMPLE_2.1_Sm_Benchmark_NoTrace), the line is not
// written at all: what is left is the library itself.
// With the argument --chain N it does one thing instead: N queued events, each of which makes a
// transition. They are processed one inside the other, so this shows how long such a chain can be.

#ifdef PSI_SM_BENCH_NO_TRACE
#define PSI_SM_TRACE(x)                                                                                                \
    do {                                                                                                               \
    } while (0)
#endif

#include "psi/sm/BaseContext.h"
#include "psi/sm/BaseState.h"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <new>
#include <string>

#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wunsafe-buffer-usage"
#pragma clang diagnostic ignored "-Wunsafe-buffer-usage-in-libc-call"
#pragma clang diagnostic ignored "-Wmissing-prototypes"
#pragma clang diagnostic ignored "-Wglobal-constructors"
#pragma clang diagnostic ignored "-Wexit-time-destructors"
#pragma clang diagnostic ignored "-Wweak-vtables"

// Every allocation of the program is counted.
static size_t g_allocations = 0;

void *operator new(size_t size)
{
    ++g_allocations;
    if (void *p = std::malloc(size ? size : 1)) {
        return p;
    }
    throw std::bad_alloc();
}

void operator delete(void *p) noexcept
{
    std::free(p);
}

void operator delete(void *p, size_t) noexcept
{
    std::free(p);
}

namespace {

using namespace psi::sm;
using Clock = std::chrono::steady_clock;

volatile uint64_t g_sink = 0;
uint64_t g_reactions = 0;

template <typename Fn>
void measure(const char *what, Fn &&fn)
{
    for (int i = 0; i < 20; ++i) {
        fn();
    }
    size_t rounds = 100;
    double seconds = 0;
    size_t allocations = 0;
    while (true) {
        const size_t allocBefore = g_allocations;
        const auto start = Clock::now();
        for (size_t i = 0; i < rounds; ++i) {
            fn();
        }
        seconds = std::chrono::duration<double>(Clock::now() - start).count();
        allocations = g_allocations - allocBefore;
        if (seconds > 0.2 || rounds > (size_t(1) << 30)) {
            break;
        }
        rounds *= 4;
    }
    std::fprintf(stderr, "%-64s %10.1f ns  %7.2f allocations\n", what, seconds / double(rounds) * 1e9, double(allocations) / double(rounds));
}

struct EvPing {
    int id = 0;
};
struct EvUnknown {
};
struct EvFlip {
};
struct EvFlipAndPost {
    int id = 0;
};
/// Deferred by StateA, discarded by StateB.
struct EvLater {
    int id = 0;
};
/// Deferred by every state.
struct EvNever {
    int id = 0;
};
/// As EvLater, with a text that does not fit into a small buffer.
struct EvBig {
    std::string text;
    uint64_t numbers[4] = {};
};

struct IState {
    virtual ~IState() = default;
    virtual const std::string &name() const = 0;

    virtual ProcessResult react(const EvPing &) = 0;
    virtual ProcessResult react(const EvUnknown &)
    {
        return ProcessResult::UnconsumedEvent;
    }
    virtual ProcessResult react(const EvFlip &) = 0;
    virtual ProcessResult react(const EvFlipAndPost &) = 0;
    virtual ProcessResult react(const EvLater &) = 0;
    virtual ProcessResult react(const EvNever &) = 0;
    virtual ProcessResult react(const EvBig &) = 0;
};

struct StateB;

struct StateA final : BaseState<IState> {
    StateA()
        : BaseState<IState>("StateA")
    {
    }
    ProcessResult react(const EvPing &ev) override
    {
        g_reactions += static_cast<uint64_t>(ev.id);
        return discard_event();
    }
    ProcessResult react(const EvFlip &) override;
    ProcessResult react(const EvFlipAndPost &) override;
    ProcessResult react(const EvLater &) override
    {
        return defer_event();
    }
    ProcessResult react(const EvNever &) override
    {
        ++g_reactions;
        return defer_event();
    }
    ProcessResult react(const EvBig &) override
    {
        return defer_event();
    }
};

struct StateB final : BaseState<IState> {
    StateB()
        : BaseState<IState>("StateB")
    {
    }
    ProcessResult react(const EvPing &ev) override
    {
        g_reactions += static_cast<uint64_t>(ev.id);
        return discard_event();
    }
    ProcessResult react(const EvFlip &) override
    {
        return transit<StateA>();
    }
    ProcessResult react(const EvFlipAndPost &ev) override
    {
        g_reactions += static_cast<uint64_t>(ev.id);
        return discard_event();
    }
    ProcessResult react(const EvLater &ev) override
    {
        g_reactions += static_cast<uint64_t>(ev.id);
        return discard_event();
    }
    ProcessResult react(const EvNever &) override
    {
        ++g_reactions;
        return defer_event();
    }
    ProcessResult react(const EvBig &ev) override
    {
        g_reactions += ev.text.size();
        return discard_event();
    }
};

ProcessResult StateA::react(const EvFlip &)
{
    return transit<StateB>();
}

ProcessResult StateA::react(const EvFlipAndPost &)
{
    return transit<StateB>(true); // the event goes to the new state
}

/// A state with a name that does not fit into the small buffer of std::string.
struct LongNameState final : BaseState<IState> {
    LongNameState()
        : BaseState<IState>("ConnectionEstablishedWaitingForHandshake")
    {
    }
    ProcessResult react(const EvPing &) override
    {
        return discard_event();
    }
    ProcessResult react(const EvFlip &) override
    {
        return transit<LongNameState>();
    }
    ProcessResult react(const EvFlipAndPost &) override
    {
        return discard_event();
    }
    ProcessResult react(const EvLater &) override
    {
        return discard_event();
    }
    ProcessResult react(const EvNever &) override
    {
        return discard_event();
    }
    ProcessResult react(const EvBig &) override
    {
        return discard_event();
    }
};

using Context = BaseContext<IState>;

} // namespace

int main(int argc, char **argv)
{
    if (argc > 2 && std::string(argv[1]) == "--chain") {
        const int count = std::atoi(argv[2]);
        Context context;
        context.transit<StateA>();
        for (int i = 0; i < count; ++i) {
            context.post_event(EvFlip {});
        }
        std::fprintf(stderr, "chain of %d transitions: ", count);
        std::fflush(stderr);
        context.process_event(EvFlip {});
        std::fprintf(stderr, "done, the state is %s\n", context.currentState().value()->name().c_str());
        return 0;
    }

    {
        Context context;
        context.transit<StateA>();
        std::fprintf(stderr, "== one event ==\n");
        measure("event the state discards", [&]() { context.process_event(EvPing {1}); });
        measure("event the state has no reaction for", [&]() { context.process_event(EvUnknown {}); });
        measure("post_event (queued, not processed)", [&]() { context.post_event(EvPing {1}); });
        context.process_event(EvFlip {}); // the posted ones are processed here
        context.process_event(EvFlip {});
    }
    {
        Context context;
        context.transit<StateA>();
        std::fprintf(stderr, "\n== transitions ==\n");
        measure("event that makes a transition", [&]() { context.process_event(EvFlip {}); });
        measure("transit<State>() called on the context", [&]() { context.transit<StateB>(); });
        measure("transition, the event goes on to the new state, and back", [&]() {
            context.process_event(EvFlipAndPost {1}); // A -> B, B discards it
            context.process_event(EvFlip {});         // B -> A
        });
    }
    {
        Context context;
        context.transit<LongNameState>();
        measure("event that makes a transition, state name of 40 chars", [&]() { context.process_event(EvFlip {}); });
    }
    {
        Context context;
        context.transit<StateA>();
        std::fprintf(stderr, "\n== queued events (each line includes two transitions, A -> B -> A) ==\n");
        measure("two transitions, nothing queued", [&]() {
            context.process_event(EvFlip {});
            context.process_event(EvFlip {});
        });
        measure("1 event deferred in A, processed in B", [&]() {
            context.process_event(EvLater {1});
            context.process_event(EvFlip {});
            context.process_event(EvFlip {});
        });
        measure("16 events deferred in A, processed in B", [&]() {
            for (int i = 0; i < 16; ++i) {
                context.process_event(EvLater {i});
            }
            context.process_event(EvFlip {});
            context.process_event(EvFlip {});
        });
        measure("256 events deferred in A, processed in B", [&]() {
            for (int i = 0; i < 256; ++i) {
                context.process_event(EvLater {i});
            }
            context.process_event(EvFlip {});
            context.process_event(EvFlip {});
        });
        measure("16 events posted, processed in B", [&]() {
            for (int i = 0; i < 16; ++i) {
                context.post_event(EvPing {i});
            }
            context.process_event(EvFlip {});
            context.process_event(EvFlip {});
        });
        const EvBig big {std::string(100, 'x'), {1, 2, 3, 4}};
        measure("1 event with a 100-char string deferred in A, processed in B", [&]() {
            context.process_event(big);
            context.process_event(EvFlip {});
            context.process_event(EvFlip {});
        });
        measure("16 events with a 100-char string deferred, processed in B", [&]() {
            for (int i = 0; i < 16; ++i) {
                context.process_event(big);
            }
            context.process_event(EvFlip {});
            context.process_event(EvFlip {});
        });
    }
    {
        Context context;
        context.transit<StateA>();
        for (int i = 0; i < 16; ++i) {
            context.process_event(EvNever {i});
        }
        measure("two transitions with 16 events that stay deferred", [&]() {
            context.process_event(EvFlip {});
            context.process_event(EvFlip {});
        });
    }
    {
        Context context;
        context.transit<StateA>();
        for (int i = 0; i < 256; ++i) {
            context.process_event(EvNever {i});
        }
        measure("two transitions with 256 events that stay deferred", [&]() {
            context.process_event(EvFlip {});
            context.process_event(EvFlip {});
        });
    }
    g_sink += g_reactions;
    std::fprintf(stderr, "\n(checksum %llu)\n", static_cast<unsigned long long>(g_sink));
    return 0;
}

#pragma clang diagnostic pop
