// Effects module tests: stacking rules, expiry, periodic ticks, granted tags, and the same result from the same inputs.
#include "effects/sim/Effects.h"

#include "mealkit/core/Hash.h"

#include <cstdio>
#include <vector>

static int g_failed = 0;
#define CHECK(x)                                                                                                       \
    do {                                                                                                               \
        if (!(x)) {                                                                                                    \
            std::printf("%s(%d): FAIL %s\n", __FILE__, __LINE__, #x);                                                  \
            ++g_failed;                                                                                                \
        }                                                                                                              \
    } while (0)

using namespace effects;

static EffectDef def(u32 duration, Stacking st, u8 maxStacks, u8 stat, stats::ModOp op, i32 amount, u16 tag = 0, u32 period = 0, i32 pAmount = 0) {
    EffectDef d;
    d.duration = duration;
    d.stacking = st;
    d.maxStacks = maxStacks;
    d.stat = stat;
    d.op = op;
    d.amount = amount;
    d.grantTag = tag;
    d.period = period;
    d.periodAmount = pAmount;
    return d;
}

int main() {
    const char* names[] = {"State.Stunned", "State.Burning"};
    tags::Registry reg;
    CHECK(reg.build(names, 2));
    const u16 stunned = reg.find("State.Stunned"), burning = reg.find("State.Burning"), state = reg.find("State");

    // ids are row index + 1
    std::vector<EffectDef> defs = {
        def(100, Stacking::Refresh, 1, 0, stats::ModOp::PercentAdd, 500),            // 1: haste +50% for 100 ticks
        def(60, Stacking::Stack, 3, 1, stats::ModOp::Add, 2000),                      // 2: +2 armor per stack, up to 3
        def(0, Stacking::Ignore, 1, 0, stats::ModOp::Override, 0, stunned),          // 3: permanent stun, speed 0, grants a tag
        def(50, Stacking::Stack, 5, 0, stats::ModOp::Add, 0, burning, 10, 3000),     // 4: burn: 3 per stack every 10 ticks
        def(0, Stacking::Stack, 4, 1, stats::ModOp::Multiply, 500),                  // 5: x0.5 per stack
    };
    const u32 n = static_cast<u32>(defs.size());

    stats::Stats s;
    stats::define(s, 0, stats::fromWhole(10));
    stats::define(s, 1, stats::fromWhole(10));
    EffectList list;
    PeriodicHits out;

    // Refresh: restarts the timer and doesn't add stacks; expires on time and the stat returns to base
    CHECK(apply(list, defs.data(), n, 1, 7, 0));
    step(list, defs.data(), n, reg, 0, s, out);
    CHECK(stats::value(s, 0) == 15000);
    CHECK(apply(list, defs.data(), n, 1, 7, 50));
    CHECK(stacksOf(list, 1) == 1);
    step(list, defs.data(), n, reg, 99, s, out);
    CHECK(stats::value(s, 0) == 15000); // refreshed at 50, now ends at 150
    step(list, defs.data(), n, reg, 149, s, out);
    CHECK(stats::value(s, 0) == 15000);
    step(list, defs.data(), n, reg, 150, s, out);
    CHECK(stats::value(s, 0) == 10000 && stacksOf(list, 1) == 0);

    // Stack: up to maxStacks, then only refreshes
    for (int i = 0; i < 5; ++i) CHECK(apply(list, defs.data(), n, 2, 1, 200));
    CHECK(stacksOf(list, 2) == 3);
    step(list, defs.data(), n, reg, 200, s, out);
    CHECK(stats::value(s, 1) == 16000); // 10 + 3 * 2
    // another source is a separate effect
    CHECK(apply(list, defs.data(), n, 2, 2, 200));
    CHECK(stacksOf(list, 2) == 4);

    // Ignore + granted tag (with the parent) + override; cleanse
    CHECK(apply(list, defs.data(), n, 3, 1, 210));
    CHECK(!apply(list, defs.data(), n, 3, 1, 211));
    step(list, defs.data(), n, reg, 211, s, out);
    CHECK(stats::value(s, 0) == 0);
    CHECK(tags::has(list.granted, stunned) && tags::has(list.granted, state));
    CHECK(countGranting(list, defs.data(), n, reg, state) == 1);
    CHECK(remove(list, 3) == 1);
    step(list, defs.data(), n, reg, 212, s, out);
    CHECK(stats::value(s, 0) == 10000 && !tags::has(list.granted, state));

    // Periodic: every 10 ticks, scaled by stacks, in the same order every time; expires with the effect
    clear(list);
    CHECK(apply(list, defs.data(), n, 4, 9, 300));
    CHECK(apply(list, defs.data(), n, 4, 9, 305)); // 2 stacks, keeps its rhythm
    u32 total = 0, ticks = 0;
    for (u32 t = 300; t <= 360; ++t) {
        step(list, defs.data(), n, reg, t, s, out);
        for (u32 i = 0; i < out.count; ++i) {
            CHECK(out.hit[i].source == 9 && out.hit[i].def == 4);
            total += static_cast<u32>(out.hit[i].amount);
            ++ticks;
        }
    }
    // second apply refreshed expiry to 355: ticks at 310, 320, 330, 340, 350 (not at 360); the first 10 ticks had 2 stacks too
    CHECK(ticks == 5 && total == 5 * 6000);
    CHECK(stacksOf(list, 4) == 0 && !tags::has(list.granted, burning));
    // late call catches up instead of skipping
    clear(list);
    apply(list, defs.data(), n, 4, 9, 400);
    step(list, defs.data(), n, reg, 425, s, out);
    CHECK(out.count == 2);

    // Multiply stacks
    clear(list);
    for (int i = 0; i < 3; ++i) apply(list, defs.data(), n, 5, 1, 500);
    step(list, defs.data(), n, reg, 500, s, out);
    CHECK(stats::value(s, 1) == 1250); // 10 * 0.5^3

    // Tag names from table rows resolve to ids
    EffectDef nd;
    CHECK(setGrantTag(nd, reg, "State.Stunned") && nd.grantTag == stunned);
    CHECK(setGrantTag(nd, reg, "") && nd.grantTag == 0);
    CHECK(!setGrantTag(nd, reg, "State.Nope") && nd.grantTag == 0);

    // removeFromSource and a full list
    clear(list);
    apply(list, defs.data(), n, 2, 5, 0);
    apply(list, defs.data(), n, 1, 5, 0);
    apply(list, defs.data(), n, 1, 6, 0);
    CHECK(removeFromSource(list, 5) == 2 && stacksOf(list, 1) == 1);
    clear(list);
    for (u32 i = 0; i < kMaxActive; ++i) CHECK(apply(list, defs.data(), n, 1, 100 + i, 0));
    CHECK(!apply(list, defs.data(), n, 1, 999, 0));
    CHECK(!apply(list, defs.data(), n, 99, 1, 0)); // bad id

    // Same inputs → same hash; a different history → different state
    EffectList a, b;
    stats::Stats sa = s, sb = s;
    for (EffectList* l : {&a, &b}) {
        apply(*l, defs.data(), n, 2, 1, 10);
        apply(*l, defs.data(), n, 4, 1, 10);
    }
    for (u32 t = 10; t < 40; ++t) {
        step(a, defs.data(), n, reg, t, sa, out);
        step(b, defs.data(), n, reg, t, sb, out);
    }
    mealkit::Hasher ha, hb;
    mealkit::reflect::hashStruct(mealkit::reflect::typeOf<EffectList>(), &a, ha);
    mealkit::reflect::hashStruct(mealkit::reflect::typeOf<EffectList>(), &b, hb);
    CHECK(ha.value == hb.value);
    apply(b, defs.data(), n, 1, 1, 40);
    mealkit::Hasher hc;
    mealkit::reflect::hashStruct(mealkit::reflect::typeOf<EffectList>(), &b, hc);
    CHECK(ha.value != hc.value);

    std::printf(g_failed ? "effects tests: %d failed\n" : "effects tests: all passed\n", g_failed);
    return g_failed ? 1 : 0;
}
