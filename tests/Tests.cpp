// Effects module tests: stacking rules, expiry, periodic ticks, granted tags, and the same result from the same inputs.
#include "effects/sim/Effects.h"
#ifdef COMBAT_KIT_DIR // module-health beside this one (tests/CMakeLists.txt)
#include "health/sim/Health.h"
#endif

#include "mealkit/core/Composition.h"
#include "mealkit/core/Hash.h"

#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>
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

// ---------------------------------------------------------------- Registered systems, as the combat kit wires them

#ifdef COMBAT_KIT_DIR
namespace sys = mealkit::systems;

MEALKIT_STRUCT(KitState) { MEALKIT_FIELD(sys::ComponentStore, parts, {}, "parts"); };

struct Rows { // what Runner::setFlow needs of a sim::Table<FlowRow>
    std::vector<std::string> ids;
    std::vector<sys::FlowRow> rows;
    u32 size() const { return static_cast<u32>(rows.size()); }
    const sys::FlowRow& operator[](u32 i) const { return rows[i]; }
};

static std::string readKit(const char* file) {
    std::ifstream in(std::string(COMBAT_KIT_DIR) + "/" + file);
    std::stringstream out;
    out << in.rdbuf();
    return out.str();
}

struct Id {
    u32 slot, generation;
};

static void testCombatKit() {
    std::string compose = readKit("game.compose");
    compose.replace(compose.find("\nkind @"), 7, "\nkind Fighter"); // not the one in the comment
    sys::Composition composition;
    std::vector<std::string> errors;
    CHECK(sys::parseComposition(compose, "kit", composition, errors));

    Rows table;
    std::istringstream lines(readKit("flow.table"));
    for (std::string line; std::getline(lines, line);) {
        const size_t space = line.find(' ');
        if (line.empty() || line[0] == '#' || line[0] == '@' || space == std::string::npos) continue;
        const std::string key = line.substr(0, space), value = line.substr(space + 1);
        if (key == "row") {
            table.ids.push_back(value);
            table.rows.emplace_back();
        } else {
            CHECK(mealkit::reflect::setFromText(mealkit::reflect::typeOf<sys::FlowRow>(), &table.rows.back(), key, value));
        }
    }
    CHECK(table.size() == 3);

    KitState state;
    sys::Runner runner;
    CHECK(runner.setup(composition, {"Fighter"}, state.parts, errors));
    CHECK(runner.setFlow(table, errors));
    for (const std::string& e : errors) std::printf("%s\n", e.c_str());
    runner.place(state.parts, "Fighter", 0, 0);
    const Id one{0, 1};
    u32 tick = 0;
    const auto run = [&](u32 ticks) {
        for (u32 i = 0; i < ticks; ++i) {
            runner.step(state.parts, ++tick);
            runner.clearEvents(); // after the step: what act reports below belongs to the next tick
        }
    };
    const auto act = [&](const char* system, const char* action, float amount) {
        runner.act(state.parts, "Fighter", one, system, action, amount, tick);
    };
    const auto body = [&] { return state.parts.find<health::Health>("Fighter", 0, "health"); };
    const auto unit = [&] { return state.parts.find<effects::Unit>("Fighter", 0, "effects"); };
    const u32 second = mealkit::Ticks::seconds(1.0f).value;
    run(1);
    CHECK(body() && unit() && body()->current == 100000 && body()->max == 100000);

    act("effects", "apply", 4); // tough: max health +25%, the share is kept
    run(1);
    CHECK(body()->max == 125000 && body()->current == 125000);
    run(10 * second);
    CHECK(body()->max == 100000 && body()->current == 100000);

    act("effects", "apply", 2); // vulnerable: +50% damage taken
    run(1);
    act("health", "damage", 10);
    CHECK(body()->current == 85000);
    act("effects", "remove", 2);
    run(1);
    act("health", "damage", 10);
    CHECK(body()->current == 75000);

    act("effects", "apply", 1); // slow
    CHECK(effects::speedOf(*unit()) > 0.59f && effects::speedOf(*unit()) < 0.61f);

    act("effects", "apply", 3); // poison: 5 points a second through a flow row
    run(2 * second);
    CHECK(body()->current == 65000);

    act("health", "damage", 1000); // death clears the effects and starts the respawn wait
    run(1);
    CHECK(body()->dead && effects::stacksOf(unit()->list, 3) == 0 && effects::speedOf(*unit()) == 1.0f);
    run(4 * second);
    CHECK(!body()->dead && body()->current == 100000);
}
#endif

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

#ifdef COMBAT_KIT_DIR
    testCombatKit();
#else
    std::printf("combat kit test skipped: no module-health beside this module\n");
#endif
    std::printf(g_failed ? "effects tests: %d failed\n" : "effects tests: all passed\n", g_failed);
    return g_failed ? 1 : 0;
}
