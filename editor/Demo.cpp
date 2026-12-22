// Haste, poison, slow and stun on one character: stacking rules, periodic ticks, stats and tags.
#include "effects/sim/Effects.h"

#include "mealkit/editor/ModuleDemo.h"

namespace {

using mealkit::f32;
using mealkit::u16;
using mealkit::u32;

constexpr u32 kEffectCount = 4;
constexpr const char* kNames[kEffectCount] = {"Haste", "Poison", "Slow", "Stun"};
constexpr const char* kTags[] = {"State.Stunned"};
constexpr const char* kCasters[] = {"Mage", "Rogue"};

struct Character {
    stats::Stats stats;
    effects::EffectList effects;
    f32 health = 100.0f; // the module only reports ticks; what they do is the game's
};

// What a game reads from its effect table
void define(effects::EffectDef (&d)[kEffectCount], const tags::Registry& registry) {
    for (effects::EffectDef& e : d) e = {};
    d[0].duration = mealkit::Ticks::seconds(5.0f).value, d[0].stat = effects::kSpeedStat, d[0].op = stats::ModOp::PercentAdd, d[0].amount = 500;
    d[1].duration = mealkit::Ticks::seconds(6.0f).value, d[1].stacking = effects::Stacking::Stack, d[1].maxStacks = 5;
    d[1].period = mealkit::Ticks::seconds(1.0f).value, d[1].periodAmount = 2;
    d[2].duration = mealkit::Ticks::seconds(4.0f).value, d[2].stacking = effects::Stacking::Ignore, d[2].stat = effects::kSpeedStat, d[2].op = stats::ModOp::Multiply, d[2].amount = 600;
    d[3].duration = mealkit::Ticks::seconds(1.5f).value, d[3].stat = effects::kSpeedStat, d[3].op = stats::ModOp::Override, d[3].amount = 0;
    effects::setGrantTag(d[3], registry, kTags[0]);
}

} // namespace

MEALKIT_MODULE_DEMO(effects_demo, "effects", "Haste, poison, slow and stun a character") {
    static mealkit::editor::ModuleDemo demo = mealkit::editor::ModuleDemo::atGameRate();
    static tags::Registry registry;
    static effects::EffectDef defs[kEffectCount];
    static Character who;
    static int caster = 0;

    const u32 steps = demo.begin(window, "Changes that last a while: they move stats, tick on a rhythm, grant tags, and follow a rule when the same one lands again.");
    if (demo.restarted()) {
        registry.build(kTags, 1);
        define(defs, registry);
        who = {};
        stats::define(who.stats, effects::kSpeedStat, 5 * stats::kOne, 0);
        effects::apply(who.effects, defs, kEffectCount, 1, 1, 0); // something to see at once
        effects::apply(who.effects, defs, kEffectCount, 2, 2, 0);
    }
    for (u32 i = 0; i < steps; ++i) {
        const u32 tick = demo.nextTick();
        effects::EffectList before = who.effects;
        effects::PeriodicHits hits;
        effects::step(who.effects, defs, kEffectCount, registry, tick, who.stats, hits);
        for (u32 h = 0; h < hits.count; ++h) {
            who.health = std::max(0.0f, who.health - static_cast<f32>(hits.hit[h].amount));
            demo.event("%s from the %s: %d damage", kNames[hits.hit[h].def - 1], kCasters[hits.hit[h].source - 1], hits.hit[h].amount);
        }
        for (u32 s = 0; s < effects::kMaxActive; ++s)
            if (before.active[s].def && !who.effects.active[s].def) demo.event("%s ended", kNames[before.active[s].def - 1]);
    }

    demo.beginMain();
    demo.section("The character");
    char text[64];
    std::snprintf(text, sizeof(text), "Health %.0f", static_cast<double>(who.health));
    demo.bar(who.health / 100.0f, text);
    const f32 speed = stats::toFloat(stats::value(who.stats, effects::kSpeedStat));
    std::snprintf(text, sizeof(text), "Speed %.1f (5 without effects)", static_cast<double>(speed));
    demo.bar(std::min(speed / 10.0f, 1.0f), text);
    ImGui::TextDisabled("State.Stunned: %s", tags::has(who.effects.granted, registry.find(kTags[0])) ? "yes" : "no");
    if (ImGui::BeginTable("##active", 4, ImGuiTableFlags_RowBg, ImVec2(0.0f, ImGui::GetTextLineHeightWithSpacing() * 8.0f))) {
        ImGui::TableSetupColumn("Active effect", ImGuiTableColumnFlags_WidthStretch, 1.0f);
        ImGui::TableSetupColumn("From", ImGuiTableColumnFlags_WidthStretch, 0.6f);
        ImGui::TableSetupColumn("Stacks", ImGuiTableColumnFlags_WidthStretch, 0.5f);
        ImGui::TableSetupColumn("Left", ImGuiTableColumnFlags_WidthStretch, 1.6f);
        ImGui::TableHeadersRow();
        for (const effects::ActiveEffect& a : who.effects.active) {
            const effects::EffectDef* d = effects::defOf(defs, kEffectCount, a.def);
            if (!d) continue;
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(kNames[a.def - 1]);
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(kCasters[a.source - 1]);
            ImGui::TableNextColumn();
            ImGui::Text("%u", a.stacks);
            ImGui::TableNextColumn();
            const u32 left = a.expiresAt > demo.tick() ? a.expiresAt - demo.tick() : 0;
            std::snprintf(text, sizeof(text), "%.1f s", static_cast<double>(mealkit::Ticks{left}.toSeconds()));
            demo.bar(static_cast<f32>(left) / static_cast<f32>(d->duration), text, ImGui::GetTextLineHeight());
        }
        ImGui::EndTable();
    }
    demo.endMain();

    demo.beginSide();
    demo.section("Apply");
    demo.choice("The mage does", &caster, 0);
    ImGui::SameLine();
    demo.choice("The rogue does", &caster, 1);
    const char* const about[kEffectCount] = {"+50 % speed; again: starts over", "2 damage/s; again: a stack", "x 0.6 speed; again: ignored", "speed 0 and a tag"};
    for (u32 e = 0; e < kEffectCount; ++e) {
        if (demo.button(kNames[e], ImGui::GetFontSize() * 5.0f)) {
            const bool done = effects::apply(who.effects, defs, kEffectCount, static_cast<u16>(e + 1), static_cast<u32>(caster) + 1, demo.tick());
            demo.event("%s: %s", kNames[e], done ? "applied" : "ignored, it is already on");
        }
        ImGui::SameLine();
        ImGui::TextDisabled("%s", about[e]);
    }
    if (demo.button("Cure poison")) effects::remove(who.effects, 2);
    ImGui::SameLine();
    if (demo.button("Heal")) who.health = 100.0f;
    demo.endSide();

    demo.lookFor({{"Poison three times", "One row with 3 stacks, 6 damage each second, and the time starts over."},
                  {"Poison as the mage and as the rogue", "Two rows: the same effect from another source is its own."},
                  {"Haste, then Stun", "Stun replaces the speed; haste is still there when it ends."}});
    demo.events();
    demo.code("MEALKIT_FIELD(effects::EffectList, effects, {}, \"Effects\");       // in your Pawn, beside stats::Stats\n"
              "\n"
              "effects::apply(p.effects, defs, defCount, kPoison, casterId, tick);  // when the dagger hits\n"
              "effects::PeriodicHits hits;\n"
              "effects::step(p.effects, defs, defCount, registry, tick, p.stats, hits);  // once a tick\n"
              "for (u32 i = 0; i < hits.count; ++i) health::damage(p.health, hits.hit[i].amount * 1000, hits.hit[i].source, kPoisonDamage, tick);");
}
