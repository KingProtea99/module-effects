// Registers effects (with their stats) for module composition (docs/index.md "Designer surface"). Games that call the
// functions of Effects.h themselves don't need this file's system.
#include "effects/sim/Effects.h"

#include "mealkit/core/SystemRegistry.h"

namespace effects {
namespace {

using mealkit::f32;
using mealkit::systems::Components;
using mealkit::systems::Context;

enum Event : u32 { kApplied, kExpired, kTick };
enum Action : u32 { kApply, kRemove, kClear };

// 1.0 as written in tuning to fixed point
i32 fixedPoint(f32 v) {
    if (!(v > -2.0e6f)) return -2000000000; // const-ok: i32 range
    return v < 2.0e6f ? static_cast<i32>(v * 1000.0f) : 2000000000; // const-ok: fixed-point scale
}

struct Defs {
    EffectDef def[kEffects];
};

Defs defsOf(const Tuning& t) {
    Defs out;
    for (u32 i = 0; i < kEffects; ++i) {
        const EffectSetup& s = t.effect[i];
        EffectDef& d = out.def[i];
        d.duration = s.duration.value;
        d.stacking = s.stacking;
        d.maxStacks = s.maxStacks;
        if (s.changes != Changes::Nothing) {
            d.stat = static_cast<mealkit::u8>(static_cast<u32>(s.changes) - 1); // Changes follows StatIndex
            d.op = stats::ModOp::PercentAdd;
            d.amount = fixedPoint(s.percent / 100.0f); // const-ok: percent
        }
        d.period = s.period.value;
        d.periodAmount = fixedPoint(s.points);
    }
    return out;
}

const tags::Registry& noTags() {
    static const tags::Registry registry;
    return registry;
}

u32 present(const EffectList& list) { // bit n: an effect numbered n + 1 is on
    u32 bits = 0;
    for (const ActiveEffect& a : list.active)
        if (a.def) bits |= 1u << (a.def - 1);
    return bits;
}

void attach(Context& c, Unit& u, u32) {
    const Tuning& t = c.tuningAs<Tuning>();
    stats::define(u.stat, kMaxHealthStat, fixedPoint(t.maxHealth), 0);
    stats::define(u.stat, kSpeedStat, fixedPoint(t.speed), 0);
    stats::define(u.stat, kDamageTakenStat, fixedPoint(t.damageTaken), 0);
}

void step(Context& c, Components<Unit> all) {
    const Defs defs = defsOf(c.tuningAs<Tuning>());
    all.forEach([&](Unit& u, u32 slot) {
        const u32 before = present(u.list);
        PeriodicHits hits;
        effects::step(u.list, defs.def, kEffects, noTags(), c.tick, u.stat, hits);
        for (u32 i = 0; i < hits.count; ++i)
            c.emit(kTick, slot, mealkit::systems::kNoObject, static_cast<f32>(hits.hit[i].amount) / 1000.0f); // const-ok: fixed point
        for (u32 gone = before & ~present(u.list); gone; gone &= gone - 1) c.emit(kExpired, slot);
    });
}

// amount: the effect's number, 1 to kEffects
bool act(Context& c, Unit& u, u32 slot, u32 action, f32 amount) {
    Defs defs = defsOf(c.tuningAs<Tuning>());
    const u32 number = amount >= 1.0f && amount < static_cast<f32>(kEffects + 1) ? static_cast<u32>(amount) : 0;
    bool done = false;
    switch (action) {
    case kApply:
        if (!number) return false;
        if (c.duration) defs.def[number - 1].duration = c.duration; // a flow row's own duration
        done = apply(u.list, defs.def, kEffects, static_cast<mealkit::u16>(number), c.source, c.tick);
        if (done) c.emit(kApplied, slot);
        break;
    case kRemove: done = number && remove(u.list, static_cast<mealkit::u16>(number)) > 0; break;
    case kClear:
        done = present(u.list) != 0;
        clear(u.list);
        u.list.dirty = true;
        break;
    default: return false;
    }
    if (u.list.dirty) rebuild(u.list, defs.def, kEffects, noTags(), u.stat); // outputs are right at once
    return done;
}

// maxHealth in points, speed and damageTaken as multipliers
f32 output(const Unit& u, u32 index) { return static_cast<f32>(stats::value(u.stat, index)) / 1000.0f; } // const-ok: fixed point

} // namespace

MEALKIT_SYSTEM(effects, "effects") {
    system.component<Unit>();
    system.tuningType<Tuning>();
    system.events = {"applied", "expired", "tick"};
    system.actions = {"apply", "remove", "clear"};
    system.outputs = {"maxHealth", "speed", "damageTaken"}; // in StatIndex order
    system.onInit<Unit, &attach>();
    system.onStep<Unit, &step>();
    system.onAct<Unit, &act>();
    system.onOutput<Unit, &output>();
}

} // namespace effects
