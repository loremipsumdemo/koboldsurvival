#include "app.h"
#include "story.h"
#include "bombs.h"
#include "building.h"
#include "camera_limit.h"
#include "prop_info.h"
#include "raid_mode.h"
#include "recipes.h"
#include "profile.h"
#include "land_work.h"

using namespace play;

void App::updateDeleteHold() {
    if (deleteHolding) {
        float hx = 0.0f, hy = 0.0f;
        const bool leftHeld = (SDL_GetMouseState(&hx, &hy) & SDL_BUTTON_LMASK) != 0;
        if (!leftHeld || !deleteHoldRect.contains(hx, hy)) {
            deleteHolding = false;
        } else if (SDL_GetTicks() - deleteHoldStart >= DELETE_HOLD_MS) {
            performDelete();
        }
    }
}

void App::updateUnitPanelState() {
    const ObjectId shown = sidebarUnitOf(world);
    const bool lone = shown != NO_OBJECT;
    if (lone && shown != lastLone) sidebarScroll = 0.0f;
    lastLone = shown;
    for (PanelId which : ALL_PANELS) {
        if (which != grabWhich && panelFolded(which)) placeOf(which) = settlePanel(which, placeOf(which), winW, winH, true);
    }
    if (itemMenu.open) {
        const Inventory* inv = world.get<Inventory>(itemMenu.unit);
        const bool same = lone && shown == itemMenu.unit;
        const bool hasItem = inv && itemMenu.slot >= 0 && itemMenu.slot < INVENTORY_SLOTS
                          && inv->slots[itemMenu.slot].item != 0;
        if (!same || !hasItem) itemMenu.open = false;
    }
    if (shown != sidebarScrollUnit) {
        sidebarScrollUnit = shown;
        sidebarScroll = 0.0f;
    }
}

void App::updateRightHold() {
    if (formationDrag && screen == Screen::Playing) {
        float mx = 0.0f, my = 0.0f;
        SDL_GetMouseState(&mx, &my);
        if (const auto at = pickGround(cam, terrain, mx, my, winW, winH)) {
            dragToX = at->first;
            dragToZ = at->second;
        }
    }
    if (rightHold && screen == Screen::Playing) {
        float hx = holdX, hz = holdZ, mhx = 0.0f, mhy = 0.0f;
        SDL_GetMouseState(&mhx, &mhy);
        if (holdTarget(winW, winH, mhx, mhy, hx, hz)) {
            holdX = hx;
            holdZ = hz;
        }
        std::vector<ObjectId> steered, routed;
        for (ObjectId u : selectedUnits(world)) {
            // Aboard an Airship, the hold flies it after the pointer, as it walks the rest
            if (const ObjectId ship = airshipOf(world, u); ship != NO_OBJECT) {
                flyAirship(world, ship, Vec2{ holdX, holdZ });
                continue;
            }
            if (clickStorey == 0 && !world.has<Upstairs>(u) && !world.has<Route>(u) && !world.has<Climbing>(u)) steered.push_back(u);
            else routed.push_back(u);
        }
        steerUnits(world, steered, Vec2{ holdX, holdZ });
        // Units on another floor, or going to one: a walk by way of the ladders, planned again when the point moves a tile
        const long long held = levelKey((int)std::floor(holdX), (int)std::floor(holdZ), clickStorey);
        if (held != holdPlanned) {
            holdPlanned = held;
            for (ObjectId u : routed) {
                if (!world.has<Climbing>(u)) moveToFloor(world, terrain, u, Vec2{ holdX, holdZ }, clickStorey);
            }
        }
        actionX = holdX;
        actionZ = holdZ;
        actionStorey = clickStorey;
        actionAlpha = 1.0f;
        markMove(holdX, holdZ);
    } else {
        rightHold = false;
        actionAlpha = std::max(0.0f, actionAlpha - dt);
    }
}

void App::updateTalkOrders() {
    if (session.dialogueUnit != NO_OBJECT) return;
    ObjectId talkNpc = NO_OBJECT, talker = NO_OBJECT;
    bool tradeTalk = false, shopTalk = false;
    for (ObjectId u : world.view<TalkOrder>()) {
        const ObjectId npcOf = world.get<TalkOrder>(u)->npc;
        if (!world.has<Entity>(npcOf)) {
            clearTalkOrders(world);
            break;
        }
        if (flatGap(world, u, npcOf) <= TALK_RANGE) {
            talkNpc = npcOf;
            talker = u;
            tradeTalk = world.get<TalkOrder>(u)->trade;
            shopTalk = world.get<TalkOrder>(u)->shop;
            break;
        }
    }
    if (talker != NO_OBJECT && tradeTalk) startFreeTrade(talkNpc, talker);
    else if (talker != NO_OBJECT) tryStartTalk(talkNpc, talker, {}, shopTalk);
}

void App::reportPropArrivals(const std::vector<PropArrival>& arrivals) {
    for (const PropArrival& a : arrivals) {
        if (a.automatic) continue;
        const Prop* p = world.get<Prop>(a.prop);
        if (!p) continue;
        const PropInfo& info = propInfo(p->kind);
        if (a.locked || a.craft == WorkStart::Locked) {
            refuse(lang("MISC_PROP_LOCKED"));
            continue;
        }
        if (a.action == PropAction::Unlock) {
            if (a.craft == WorkStart::SkillTooLow) {
                refuse(lang("MISC_LOCK_NOT_PICKABLE"));   // a raid's locks (Bombs only), or a beast's paws
            } else if (a.craft == WorkStart::PickFailed) {
                refuse(lang("MISC_LOCKPICK_FAILED_ALREADY"));
            } else if (a.craft == WorkStart::Full) {
                refuse(lang("MISC_PROP_TAKEN"));
            }
            continue;
        }
        if (a.action == PropAction::Lock || a.action == PropAction::Evacuate) {
            if (a.started) playSfx(Sfx::UiToggle);
            continue;
        }
        if (a.occupyBanned) {
            logBlocked(langf("MISC_CANT_OCCUPY_YET", { nameOf(world, a.unit) }), a.unit);
            continue;
        }
        if (a.action == PropAction::Inventory) {
            if (!(session.storageProp == a.prop && session.storageUnit == a.unit)) {
                closeStorage();
                session.storageProp = a.prop;
                session.storageUnit = a.unit;
                itemMenu.open = false;
            }
            continue;
        }
        if (a.corpse) {
            refuse(lang("MISC_CORPSE_NO_PLACE"));
            continue;
        }
        if (a.notAnimal) {
            refuse(lang("MISC_TAMING_CAGE_ANIMALS_ONLY"));
            continue;
        }
        if (a.placed) continue;
        if (a.unreachable) {
            logBlocked(langf("MISC_UNIT_CANT_REACH", { nameOf(world, a.unit), propNameOf(world, a.prop) }), a.unit);
        } else if (a.taken && info.use == PropUse::Occupy) {
            refuse(lang("MISC_PROP_TAKEN"));
        } else if (a.taken) {
            refuse(langf("MISC_PROP_WORKERS_FULL", { std::to_string(info.workers) }));
        } else if (info.advanced && a.craft == WorkStart::NoInput) {
            // An Advanced Crafting prop: why its order can't be worked
            const char* why = craftBlock(world, a.prop);
            refuse(lang(why ? why : "MISC_CRAFT_MISSING"));
        } else if (info.use == PropUse::Crafting && a.craft == WorkStart::NoInput) {
            refuse(langf("MISC_CRAFT_NEEDS", { info.input == INPUT_COOKABLE ? std::string(lang("MISC_FOOD_TO_COOK")) : info.input == INPUT_SMELTABLE ? std::string(lang("MISC_ORE_TO_SMELT"))
                                                                                 : itemNameOf(info.input) }));
        }
    }
}

void App::showWorkGains(const std::vector<WorkGain>& gains) {
    for (const WorkGain& g : gains) {
        switch (g.kind) {
        case WorkGain::Kind::Item:
            addTradeLabel(tradeLabels, TradeLabel{ g.unit, itemGainLabel(1, itemNameOf(g.item)), 0.0f });
            queueSoundFrom(world, propInfo((PropKind)g.propKind).doneSound, g.unit);
            break;
        case WorkGain::Kind::Unlocked:
            addTradeLabel(tradeLabels, TradeLabel{ g.unit, lang("MISC_UNLOCKED"), 0.0f });
            queueSoundFrom(world, Sfx::Unlocked, g.unit);
            break;
        case WorkGain::Kind::LockpickFailed:
            addTradeLabel(tradeLabels, TradeLabel{ g.unit, lang("MISC_LOCKPICK_FAILED"), 0.0f });
            queueSoundFrom(world, Sfx::LockpickFailed, g.unit);
            break;
        case WorkGain::Kind::Trained:
            queueSoundFrom(world, Sfx::DoneTraining, g.unit);
            addTradeLabel(tradeLabels, TradeLabel{ g.unit, langf("MISC_XP_GAINED", { std::to_string((int)std::lround(g.xp)), statName((StatId)g.item) }), 0.0f });
            break;
        }
    }
}

void App::playWorkSounds() {
    std::map<ObjectId, float> nextTicks;
    std::vector<ObjectId> pickedProps;
    for (ObjectId u : world.view<Working>()) {
        const Working* wk = world.get<Working>(u);
        if (wk->unlocking) pickedProps.push_back(wk->prop);
    }
    std::sort(pickedProps.begin(), pickedProps.end());
    for (ObjectId e : world.view<PropWork, Prop, Transform>()) {
        const PropWork* pw = world.get<PropWork>(e);
        if (pw->workers <= 0) continue;
        const Transform* pt = world.get<Transform>(e);
        if (std::hypot(pt->x - cam.focusX, pt->z - cam.focusZ) > WORK_SOUND_RANGE) continue;
        const PropKind kind = world.get<Prop>(e)->kind;
        const bool picking = std::binary_search(pickedProps.begin(), pickedProps.end(), e);
        const Sfx sound = picking ? Sfx::WorkLockpick : propInfo(kind).workSound;
        if (sound == Sfx::Count) continue;
        const float every = sound == Sfx::ForgeBurning ? FORGE_SOUND_SECONDS : WORK_SOUND_SECONDS;
        float t = workSoundTimers.count(e) ? workSoundTimers[e] : every * 0.5f;
        t += dt;
        if (t >= every) {
            t = 0.0f;
            queueSoundFrom(world, sound, e);
        }
        nextTicks[e] = t;
    }
    workSoundTimers.swap(nextTicks);
}

void App::autosaveTick() {
    if (debugRoom.active || world.resource<RaidModeState>().on || dungeonRunning()) return;   // a Debug Room, a raid or a dungeon is never saved
    const float limit = settings.autosaveMinutes * 60.0f;
    // A second ahead, so the autosave has a picture of the world to keep beside it
    if (settings.autosaveMinutes > 0 && autoTimer < limit - 1.0f && autoTimer + dt >= limit - 1.0f) renderer.requestSceneGrab();
    autoTimer += dt;
    if (settings.autosaveMinutes > 0 && autoTimer >= settings.autosaveMinutes * 60.0f) {
        autoTimer = 0.0f;
        if (autosaveNow()) {
            showNotice(lang("MISC_AUTOSAVED"));
            playSfx(Sfx::UiSaved);
        } else {
            refuse(lang("MISC_AUTOSAVE_FAILED"));
        }
    }
}

void App::updateCamera() {
    if (screen != Screen::Playing) return;
    if (!editing && !bpEdit.active && !debugRoom.active) selectReturningMilitary(world, cameraLeash);
    updateNoUnits();
    if (session.dialogueUnit == NO_OBJECT && !(editing && editor.editingName)) panWithKeys(dt, settings.edgeScroll && !leftDown && !middleDown);
    if (followUnit != NO_OBJECT && !followUnitCamera(world, cam, followUnit)) {
        // A DEMO-NPC's mission: the followed unit lost, the camera goes on with the next of the party (a hand on the camera
        // has already let go of it, so this is only a loss)
        const StoryState& st = world.resource<StoryState>();
        followUnit = st.mission != 0 && st.demo ? firstSquadUnit(world) : NO_OBJECT;
    }
    if (debugRoom.active) siegeTour(dt);
    if (!editing && !bpEdit.active && !debugRoom.active) keepCameraLeashed(world, cam, cameraLeash, dt);
    PROFILED("floorView", updateFloorView());
    cam.updateClearance(terrain);
    if (terrain.streamed()) PROFILED("terrain.stream", terrain.stream(streamFocuses(world, cam), streamRadiusFor(viewDistanceTiles(settings)), STREAM_LOADS_PER_FRAME));
}

void App::stepSimulation() {
    if (screen != Screen::Playing || editing) return;
    // The Debug Room runs the game only in a live scene (Combat) while it is started; otherwise only its clock goes by,
    // when asked to. A live scene may run faster than real time (its speed).
    int speed = std::clamp(session.speed, 1, GameLogLayout::SPEED_MOST);   // the Information panel's Speed tab
    if (debugRoom.active) {
        updateDebugRoom();
        if (!debugRoom.live || !debugRoom.running) return;
        speed = std::max(1, debugRoom.speed);
    }
    if (world.resource<StoryState>().mission != 0 && storySpeed > 1) speed = storySpeed;   // set only by the control file's tests
    if (session.paused) return;
    if (world.resource<RaidModeState>().over) return;   // a raid's time is up: the world stops under its end window
    if (bpEdit.active) {
        PROFILED("blueprintEditor", updateBlueprintEditor());
        return;
    }
    const float frameDt = dt;
    simLeft += frameDt * (float)speed;
    dt = SIM_STEP_SECONDS;
    int steps = 0;
    const bool statsOnly = statsOnlyNow();
    const int mostSteps = statsOnly ? 1 << 30 : SIM_MOST_STEPS_PER_FRAME * speed;
    const Uint64 frameStart = SDL_GetTicksNS();
    const Uint64 frameEnd = frameStart + (Uint64)STATS_ONLY_FRAME_MS * 1000000ull;
    // Faster than real time, the simulation gets SIM_FAST_FRAME_MS of each frame and no more: a big battle at x8 then runs as fast as
    // the computer can while the game still draws at 30 frames a second or better, instead of dropping to a few (the War test).
    const Uint64 fastEnd = frameStart + (Uint64)SIM_FAST_FRAME_MS * 1000000ull;
    bool overBudget = false;
    if (statsOnly) simLeft = 1e9f;   // stats only: as fast as the computer goes, for STATS_ONLY_FRAME_MS a frame
    while (simLeft >= SIM_STEP_SECONDS && steps < mostSteps) {
        if (statsOnly && (steps & 15) == 0 && steps > 0 && SDL_GetTicksNS() >= frameEnd) break;
        if (!statsOnly && speed > 1 && steps > 0 && SDL_GetTicksNS() >= fastEnd) {
            overBudget = true;
            break;
        }
        updateTalkOrders();
        if (session.paused) break;
        {
            PROFILE_SCOPE("step: simBefore");
            simBefore.clear();
            for (ObjectId u : world.view<Entity, Transform>()) simBefore.push_back({ u, *world.get<Transform>(u) });
        }
        PROFILED("step: total", stepGame());
        endBrokenConversation();
        simLeft -= SIM_STEP_SECONDS;
        ++steps;
        if (debugRoom.active) {
            debugRoom.liveSeconds += SIM_STEP_SECONDS;
            debugRoomStep();
            if (!debugRoom.running) break;   // the fight was decided on this step, and a control run stops there
            // A run told to go so long (the control channel's `run <seconds>`) stops on the step it reaches it
            if (debugRoom.runUntil >= 0.0 && debugRoom.liveSeconds >= debugRoom.runUntil) {
                debugRoom.running = false;
                break;
            }
        }
    }
    if (steps == mostSteps || statsOnly || overBudget) simLeft = std::min(simLeft, SIM_STEP_SECONDS);
    dt = frameDt;
}

// For the frame's drawing, each unit stands between where the last two steps put it, by how far the clock has gone into
// the next step. Without this, motion would stutter whenever the screen does not run at the step rate. Everything from
// here to the end of the frame only reads the places, and putUnitsBack ends it, so the game itself never sees them.
void App::placeUnitsBetweenSteps() {
    const float along = std::clamp(simLeft / SIM_STEP_SECONDS, 0.0f, 1.0f);
    simTrue.clear();
    for (const auto& [u, before] : simBefore) {
        Transform* t = world.get<Transform>(u);
        if (!t || (t->x == before.x && t->y == before.y && t->z == before.z)) continue;
        simTrue.push_back({ u, *t });
        t->x = before.x + (t->x - before.x) * along;
        t->y = before.y + (t->y - before.y) * along;
        t->z = before.z + (t->z - before.z) * along;
    }
}

void App::putUnitsBack() {
    for (const auto& [u, place] : simTrue) {
        if (Transform* t = world.get<Transform>(u)) *t = place;
    }
    simTrue.clear();
}

// Puts on screen what the world says happened. A simulation step adds to it, and so do the player's clicks between steps.
void App::showEvents() {
    SimEvents ev = takeEvents(world);
    reportPropArrivals(ev.arrivals);
    for (const auto& [looter, looted] : ev.lootOpened) {
        closeStorage();
        session.lootUnit = looted;
        session.lootBy = looter;
        playSfx(Sfx::UiMenuOpen);
    }
    for (ObjectId u : ev.wakes.woke) {
        addTradeLabel(tradeLabels, TradeLabel{ u, langf("MISC_EFFECT_LABEL", { lang("UILABEL_HEALTH"), "+" + std::to_string(RECOVERY_HEALTH) }), 0.0f });
        queueSoundFrom(world, Sfx::Recovers, u);
    }
    for (ObjectId u : ev.wakes.died) queueSoundFrom(world, Sfx::Dies, u);
    showWorkGains(ev.gains);

    for (const LogLine& ln : ev.log) gameLog.add(ln);
    const size_t logCount = gameLog.lines.size();
    if (logCount > logSeen && logOffset > 0) logOffset += (int)(logCount - logSeen);
    logSeen = logCount;
    floatingNumbers.insert(floatingNumbers.end(), ev.floats.begin(), ev.floats.end());
    // A struck thing smokes at most once a HIT_SMOKE_GAP: at x16 it would be struck many times a frame
    for (const Puff& p : ev.puffs) {
        if (p.kind == PuffKind::Hit) {
            const bool fresh = std::none_of(puffs.begin(), puffs.end(), [&](const Puff& o) { return o.kind == PuffKind::Hit && o.on == p.on && o.age < HIT_SMOKE_GAP; });
            if (!fresh) continue;
        }
        puffs.push_back(p);
    }
    for (const TradeLabel& l : ev.labels) addTradeLabel(tradeLabels, l);
    soundsToPlay.insert(soundsToPlay.end(), ev.sounds.begin(), ev.sounds.end());

    // What was queued just above
    const SimEvents more = takeEvents(world);
    soundsToPlay.insert(soundsToPlay.end(), more.sounds.begin(), more.sounds.end());
}

void App::stepGame() {
    PROFILED("step: simStep", simStep(world, terrain, rng, gs, dt, runMode));
    storySystem(world, terrain, gs.clockSeconds, dt);   // a Story Mode mission's goals, fails, lines and demo player
    raidModeSystem(world, gs.clockSeconds);             // a raid's score, defenders and end
    for (FloatingNumber& f : floatingNumbers) f.age += dt;
    floatingNumbers.erase(std::remove_if(floatingNumbers.begin(), floatingNumbers.end(),
                                         [](const FloatingNumber& f) { return f.age >= FLOAT_LIFE; }),
                          floatingNumbers.end());
    PROFILED("step: showEvents", showEvents());
    PROFILED("playWorkSounds", playWorkSounds());
    PROFILED("autosaveTick", autosaveTick());
}

void App::closeStalePanels() {
    if (session.storageProp != NO_OBJECT) {
        const Needs* sn = world.get<Needs>(session.storageUnit);
        const std::vector<ObjectId> picked = selectedUnits(world);
        if (!world.has<Storage>(session.storageProp) || !world.has<Entity>(session.storageUnit) ||
            (sn && sn->hp <= 0) || flatGap(world, session.storageUnit, session.storageProp) > STORAGE_CLOSE_RANGE ||
            (picked.size() == 1 && picked[0] != session.storageUnit)) {
            closeStorage();
        }
    }
    if (session.quantity.open && session.quantity.toStorage && session.storageProp == NO_OBJECT) session.quantity.open = false;
    if (session.lootUnit != NO_OBJECT) {
        if (!outCold(world, session.lootUnit) || !world.has<Entity>(session.lootBy) || outCold(world, session.lootBy) ||
            flatGap(world, session.lootBy, session.lootUnit) > LOOT_RANGE) {
            closeLoot();
        }
    }
    if (screen == Screen::Playing && selectedUnits(world).empty()) {
        const ObjectId first = firstSquadUnit(world);
        if (first != NO_OBJECT) world.add(first, Selected{});
    }
    if (session.inspectUnit != NO_OBJECT && !world.has<Entity>(session.inspectUnit)) session.inspectUnit = NO_OBJECT;
    if (!unitTabEnabled(world, sidebarUnitOf(world), unitTab)) unitTab = UnitTab::Profile;
    if (session.contextMenu.open && ((!world.has<Entity>(session.contextMenu.target) && !world.has<Prop>(session.contextMenu.target)) ||
                             session.dialogueUnit != NO_OBJECT)) {
        session.contextMenu.open = false;
    }
}

void App::playQueuedSounds() {
    showEvents();
    std::vector<QueuedSound> queued;
    queued.swap(soundsToPlay);
    std::array<float, (size_t)Sfx::Count> volume{}, pan{};
    volume.fill(-1.0f);
    float ex = 0.0f, ey = 0.0f, ez = 0.0f;
    cam.eye(ex, ey, ez);
    const Mat4 vp = cam.viewProj((float)winW / (float)std::max(1, winH));
    for (QueuedSound q : queued) {
        // An explosion: its A or its B (the next key), by whether this millisecond is odd or even
        if (q.sfx == Sfx::ExplosionWoodA || q.sfx == Sfx::ExplosionStoneA || q.sfx == Sfx::ExplosionMetalA || q.sfx == Sfx::ExplosionCrystalA) {
            if (SDL_GetTicks() % 2 == 1) q.sfx = (Sfx)((int)q.sfx + 1);
        }
        if (!settings.craftGatherSounds && isCraftGatherSfx(q.sfx)) continue;
        // A Bomb going off near where the camera looks shakes the view (the Screen shake setting): harder the nearer, gone by 30 tiles
        if (q.placed && isExplosionSfx(q.sfx) && settings.screenShake) {
            const float d = std::hypot(q.x - cam.focusX, q.z - cam.focusZ);
            const float k = std::clamp(1.0f - d / SHAKE_REACH, 0.0f, 1.0f);
            if (k > 0.0f) {
                shakeStrength = std::max(k, SDL_GetTicks() < shakeUntil ? shakeStrength * (float)(shakeUntil - SDL_GetTicks()) / SHAKE_MS : 0.0f);
                shakeUntil = SDL_GetTicks() + SHAKE_MS;
            }
        }
        float v = 1.0f, p = 0.0f;
        if (q.placed) {
            v = soundGain(std::sqrt((q.x - ex) * (q.x - ex) + (q.y - ey) * (q.y - ey) + (q.z - ez) * (q.z - ez)), isExplosionSfx(q.sfx));
            const float cx = vp.m[0] * q.x + vp.m[4] * q.y + vp.m[8] * q.z + vp.m[12];
            const float cw = vp.m[3] * q.x + vp.m[7] * q.y + vp.m[11] * q.z + vp.m[15];
            p = cw > 1e-4f ? soundPan(cx / cw) : 0.0f;
        }
        const size_t i = (size_t)q.sfx;
        if (i < volume.size() && v > volume[i]) {
            volume[i] = v;
            pan[i] = p;
        }
    }
    auto heard = [&](Sfx s) { return volume[(size_t)s] >= 0.0f; };
    const bool particular = heard(Sfx::Equip) || heard(Sfx::Unequip) || heard(Sfx::Drop) || heard(Sfx::Pickup) ||
                            heard(Sfx::Store) || heard(Sfx::Take) || heard(Sfx::GearChanged) || heard(Sfx::Eat) ||
                            heard(Sfx::Drink) || heard(Sfx::Poison);
    if (heard(Sfx::Hit)) volume[(size_t)Sfx::Miss] = -1.0f;
    if (particular) volume[(size_t)Sfx::ItemMove] = -1.0f;
    for (size_t i = 0; i < volume.size(); ++i) {
        if (volume[i] >= 0.0f) playSfx((Sfx)i, volume[i], pan[i]);
    }
    size_t selKey = 0, selCount = 0;
    for (ObjectId u : world.view<Selected>()) {
        selKey = selKey * 31u + (size_t)u + 1u;
        ++selCount;
    }
    if (screen == Screen::Playing && selKey != lastSelectionKey && selCount > 0) playSfx(Sfx::UiSelect);
    lastSelectionKey = selKey;
}

void App::update() {
    updateDeleteHold();
    if (mapEditing) mapEditorUpdate();
    updateSweepHold();

    const Uint64 now = SDL_GetTicksNS();
    dt = (float)((double)(now - lastTicks) / 1e9);
    lastTicks = now;
    if (dt > 0.25f) dt = 0.25f;
    if (noticeSec > 0.0f) noticeSec -= dt;
    // A raid test in stats only is quiet unless its Sound button is on (hundreds of game seconds of noise a real second); every other
    // mode keeps the player's sound. The player's settings are not changed
    if (const bool mute = statsOnlyNow() && !tests.statsSound; mute != statsMuted) {
        statsMuted = mute;
        setSfxMuted(mute);
        applyAudio();
    }
    // Even while paused, new and loaded units go straight into squads
    if (screen == Screen::Playing && gameActive) PROFILED("update: settleSquads", settleSquads(world));
    if (screen == Screen::Playing) PROFILED("update: unitPanelState", updateUnitPanelState());
    if (screen == Screen::Playing) PROFILED("update: followSquad", followSelectionSquad());
    pivotAlpha = std::clamp(pivotAlpha + (middleDown ? 1.0f : -1.0f) * dt * 4.0f, 0.0f, 1.0f);
    updateRightHold();
    // The Debug View's switches go off on leaving the game: on the title screen and its menus, and any other mode
    if (screen != Screen::Playing && screen != Screen::Pause && screen != Screen::Settings) resetDebugView();
    renderer.setShowNavmesh(devShowNavmesh || debugFlag(DebugViewFlag::Navmesh));
    renderer.setTreeClock(gs.clockSeconds);
    moveMarkTime = std::max(0.0f, moveMarkTime - dt);

    showEvents();
    cam.mapSize = (float)terrain.size();
    cam.viewRange = (float)settings.detailRange;

    session.talkCooldown = std::max(0.0f, session.talkCooldown - dt);
    if (screen == Screen::MapSelect) updateMapPick();
    stepSimulation();
    updateRaidMode();
    updateDungeonMode(dt);
    if (screen == Screen::Playing) updateDisbandHold();
    PROFILED("update: placeBetween", placeUnitsBetweenSteps());
    PROFILED("update: camera", updateCamera());

    PROFILED("closeStalePanels", closeStalePanels());
    PROFILED("playQueuedSounds", playQueuedSounds());
}

void App::updateHover() {
    const std::string title = gameTitle();   // the game's name only (the date is in the game's own clock)
    if (title != lastTitle) {
        SDL_SetWindowTitle(window, title.c_str());
        lastTitle = title;
    }

    hud.clear();
    mouseX = mouseY = 0.0f;
    SDL_GetMouseState(&mouseX, &mouseY);
    // A pointer outside the window points at nothing (it was taken as the top-left corner: hover tooltips showed there)
    if (SDL_GetMouseFocus() != window) mouseX = mouseY = -10000.0f;
    if (control.on && control.pointerX >= 0.0f) {   // the control link's hover: a stand-in pointer, the real one left where it is
        mouseX = control.pointerX;
        mouseY = control.pointerY;
    }
    // The text overflow check judges the layouts, not where the mouse happens to rest: no pointer, so no hover tooltip over a list
    if (textCheck.running && control.pointerX < 0.0f) mouseX = mouseY = -10000.0f;
    renderer.setMouse(mouseX, mouseY);
    mouseOnPanels.reset();
    unitsUnderMouse.clear();
    itemsUnderMouse.clear();
    // What is under a pointer that has not moved, with the camera still, is looked for again every HOVER_REUSE_MS rather than
    // every frame: the ray tests over every unit, item and prop are the dearest thing an idle frame does
    constexpr Uint64 HOVER_REUSE_MS = 100;
    const Uint64 hoverNow = SDL_GetTicks();
    const bool hoverStill = hover.filled && hover.x == mouseX && hover.y == mouseY && hover.screen == screen && hover.winW == winW &&
                            hover.winH == winH && hover.focusX == cam.focusX && hover.focusY == cam.focusY && hover.focusZ == cam.focusZ &&
                            hover.yaw == cam.yaw && hover.pitch == cam.pitch && hover.distance == cam.distance && hover.lift == cam.lift &&
                            hover.revision == world.revision<Transform>() && hoverNow - hover.tick < HOVER_REUSE_MS;
    if (!hoverStill) {
        hover = HoverCache{};
        hover.filled = true;
        hover.x = mouseX;
        hover.y = mouseY;
        hover.screen = screen;
        hover.winW = winW;
        hover.winH = winH;
        hover.focusX = cam.focusX;
        hover.focusY = cam.focusY;
        hover.focusZ = cam.focusZ;
        hover.yaw = cam.yaw;
        hover.pitch = cam.pitch;
        hover.distance = cam.distance;
        hover.lift = cam.lift;
        hover.revision = world.revision<Transform>();
        hover.tick = hoverNow;
    }
    std::vector<ObjectId> propsUnder;
    auto propsAt = [&](float x, float y) -> const std::vector<ObjectId>& {
        if (x == mouseX && y == mouseY) {
            if (!hover.hasProps) {
                hover.props = renderer.propsAtPixel(world, cam, x, y, winW, winH);
                hover.hasProps = true;
            }
            return hover.props;
        }
        propsUnder = renderer.propsAtPixel(world, cam, x, y, winW, winH);
        return propsUnder;
    };
    if (screen == Screen::Playing && world.resource<Graveyard>().haunted) {
        hud.push_back({ langf("UILABEL_HUD_HAUNTED", { std::to_string(unappeasedGhosts(world)) }), RGBA{ 1.0f, 0.45f, 0.4f, 1.0f } });
    }
    if (screen == Screen::Playing) {
        std::vector<HudEntry> under;
        if (!hover.hasUnits) {
            hover.units = renderer.entitiesAtPixel(world, cam, mouseX, mouseY, winW, winH);
            hover.hasUnits = true;
        }
        // A unit may have gone since it was looked for
        unitsUnderMouse.clear();
        for (ObjectId u : hover.units) {
            if (world.has<Name>(u)) unitsUnderMouse.push_back(u);
        }
        for (ObjectId u : unitsUnderMouse)
            under.push_back({ world.get<Name>(u)->text, HUD_UNIT_COLOR });

        if (!hover.hasItems) {
            hover.items = renderer.groundItemsAtPixel(world, terrain, cam, mouseX, mouseY, winW, winH);
            hover.hasItems = true;
        }
        itemsUnderMouse.clear();
        for (ObjectId g : hover.items) {
            if (world.has<GroundItem>(g)) itemsUnderMouse.push_back(g);
        }
        std::vector<ObjectId> items = itemsUnderMouse;
        if ((SDL_GetModState() & SDL_KMOD_ALT) != 0) {
            const ObjectId labelled = renderer.groundItemAtPixel(world, terrain, cam, mouseX, mouseY, winW, winH);
            if (labelled != NO_OBJECT && std::find(items.begin(), items.end(), labelled) == items.end())
                items.insert(items.begin(), labelled);
        }
        for (ObjectId e : items) {
            under.push_back({ itemNameOf(world.get<GroundItem>(e)->item), HUD_ITEM_COLOR });
        }

        for (ObjectId e : propsAt(mouseX, mouseY)) {
            std::string name = propDisplayName(world, e);
            // A building piece says what it is made of: "Wall (Stone)"
            if (const Material* m = world.get<Material>(e); m && world.has<Prop>(e) && takesMaterial(world.get<Prop>(e)->kind)) {
                static const char* const KEYS[] = { "MISC_PIECE_WOOD", "MISC_PIECE_STONE", "MISC_PIECE_METAL", "MISC_PIECE_CRYSTAL" };
                const char* key = m->kind == BuildMaterial::Stone ? KEYS[1] : m->kind == BuildMaterial::Iron ? KEYS[2] : m->kind == BuildMaterial::Crystal ? KEYS[3] : KEYS[0];
                name = langf("MISC_NAME_WITH_MATERIAL", { name, lang(key) });
            }
            {
                const Lock* lk = world.get<Lock>(e);
                std::string shown = lockShutFor(world, e, NO_OBJECT) ? langf("MISC_LOCKED_NAME", { name }) : name;
                if (lk && lk->locked && lk->pickFailed) shown += " " + lang("MISC_LOCKPICK_FAILED_TAG");
                under.push_back({ shown, HUD_PROP_COLOR });
            }
            for (const std::string& line : altarInfoLines(world, e)) under.push_back({ line, HUD_PROP_COLOR });
            if (const std::string land = landInfoLine(world, e); !land.empty()) under.push_back({ land, HUD_PROP_COLOR });   // land_work.h
        }

        for (size_t i = 0; i < under.size() && i < HOVER_NAME_LIMIT; ++i) hud.push_back(under[i]);
        if (under.size() > HOVER_NAME_LIMIT) hud.push_back({ "...", HUD_UNIT_COLOR });
    }

    ObjectId nearestProp = NO_OBJECT;
    if (screen == Screen::Playing && !panelOpen && !mapOpen && !session.contextMenu.open && !itemMenu.open
        && session.dialogueUnit == NO_OBJECT && !mouseOverPanels()) {
        const std::vector<ObjectId>& props = propsAt(mouseX, mouseY);
        if (!props.empty()) nearestProp = props.front();
    }
    if (nearestProp != hoverProp) {
        hoverProp = nearestProp;
        hoverPropSince = SDL_GetTicks();
    }

    {
        // The claims are worked out once for everything below (the selection, the spot checked, the rings drawn)
        const std::vector<Claim> claims = claimsOf(world);
        const bool inClaim = selectionInClaim(world, claims);
        if (session.buildPick.any() && !buildAnywhere(session.buildPick) && !inClaim && !editing && !bpEdit.active) session.buildPick = {};
        renderer.setBuildInClaim(inClaim || bpEdit.active);
        renderer.setDeveloperOpen(devSpawn.open);
        if (screen != Screen::Playing || editing) {
            planPick.active = false;
            planPopup.open = false;
        }
        renderer.setPlanPopupOpen(planPopup.open);
        float bmx = 0.0f, bmy = 0.0f;
        SDL_GetMouseState(&bmx, &bmy);
        if (control.on && control.pointerX >= 0.0f) {   // the control link's hover, as for the rest of the frame
            bmx = control.pointerX;
            bmy = control.pointerY;
        }
        const bool placing = session.buildPick.placing() && screen == Screen::Playing && !panelOpen && !mapOpen
                             && session.dialogueUnit == NO_OBJECT && !optimizeAllOpen && session.disbandTarget == NO_OBJECT;
        BuildPreview bp;
        if (placing && session.wallDrag) {
            // The row of walls being dragged out: each one's four tiles, green where it may go and red where not
            const PropInfo& wi = propInfo(session.buildPick.kind);
            const float wyaw = (float)(session.buildDir % 4) * 1.5707963f;
            for (const auto& [x, z] : wallRow(bmx, bmy)) {
                const bool ok = checkBuildSpot(world, terrain, session.buildPick.kind, x, z, session.buildLevel, FACTION_PLAYER, &claims, wyaw) == BuildCheck::Ok;
                const int x0 = (int)std::floor(x - 0.5f * (float)wi.tilesW + 0.01f), z0 = (int)std::floor(z - 0.5f * (float)wi.tilesD + 0.01f);
                for (int tz = z0; tz < z0 + wi.tilesD; ++tz) {
                    for (int tx = x0; tx < x0 + wi.tilesW; ++tx) {
                        bp.marks.push_back({ tx, tz, terrain.heightAt(tx + 0.5f, tz + 0.5f) + storeyBaseHeight(session.buildLevel) + 0.14f, ok ? 1 : 2 });
                    }
                }
            }
        } else if (placing && !mouseOverPanels() && propInfo(session.buildPick.kind).wallDecor) {
            // A wall decoration: the shape of its model on the side of the wall under the pointer, green where it may hang and red where not
            if (const auto side = wallSideAt(bmx, bmy)) {
                const PropKind kind = session.buildPick.kind;
                const PropInfo& wi = propInfo(kind);
                const float wyaw = (float)side->side * 1.5707963f;
                const ObjectId wall = wallTileAt(world, side->tx, side->tz, side->storey);
                bp.mount = true;
                bp.kind = kind;
                bp.yaw = wyaw;
                bp.x = (float)side->tx + 0.5f + std::sin(wyaw) * wallDecorOut(wi);
                bp.z = (float)side->tz + 0.5f + std::cos(wyaw) * wallDecorOut(wi);
                bp.mountY = (wall != NO_OBJECT ? world.get<Transform>(wall)->y : terrain.heightAt(bp.x, bp.z)) + wi.mountY;
                bp.valid = checkBuildSpot(world, terrain, kind, (float)side->tx + 0.5f, (float)side->tz + 0.5f, side->storey, FACTION_PLAYER,
                                          &claims, wyaw) == BuildCheck::Ok;
            }
        } else if (placing && !mouseOverPanels()) {
            if (auto hit = buildPickAt(bmx, bmy); hit && !previewBuilding(bp, hit->first, hit->second)) {
                bp.on = true;
                bp.kind = session.buildPick.kind;
                snapBuildSpot(session.buildPick.kind, hit->first, hit->second, bp.x, bp.z);
                const int storey = propInfo(session.buildPick.kind).claimsLand ? 0 : session.buildLevel;
                bp.lift = storeyBaseHeight(storey);
                bp.yaw = propInfo(session.buildPick.kind).perimeter || propInfo(session.buildPick.kind).slope
                             ? (float)(session.buildDir % 4) * 1.5707963f : 0.0f;
                if (bombPlacing()) {
                    // One bomb to a tile: red where one is, or is on its way
                    bp.valid = bombSpotOk(world, terrain, bp.x, bp.z, storey) && !bombSpotOrdered(world, bp.x, bp.z, storey);
                    bombPreview(bp, storey);
                } else {
                    bp.valid = buildSpotOk(session.buildPick.kind, bp.x, bp.z, storey, claims, bp.yaw);
                }
                // The way it faces (a Perimeter piece's outer side) or rises (a Slope), as an arrow ahead of it
                if (propInfo(session.buildPick.kind).perimeter || propInfo(session.buildPick.kind).slope) {
                    const int d = session.buildDir % 4;
                    const float away = propInfo(session.buildPick.kind).slope ? 2.5f : 2.0f;
                    bp.arrow = true;
                    bp.arrowX = bp.x + (float)STAIRS_DX[d] * away;
                    bp.arrowZ = bp.z + (float)STAIRS_DZ[d] * away;
                    bp.arrowDX = (float)STAIRS_DX[d];
                    bp.arrowDZ = (float)STAIRS_DZ[d];
                }
            }
        }
        if (placing) updateBuildPaint();
        else session.foundationDrag = session.floorDrag = session.paintPiece = session.wallDrag = false;
        if (!session.buildPick.areaTool()) session.areaDrag = false;
        else if (screen == Screen::Playing && !panelOpen && !mapOpen && session.dialogueUnit == NO_OBJECT && !mouseOverPanels()) {
            // The area to deconstruct or cancel, in red as it is dragged out
            if (const auto hit = buildPickAt(bmx, bmy)) {
                const int tx = (int)std::floor(hit->first), tz = (int)std::floor(hit->second);
                if (session.areaDrag) {
                    bp.rect = true;
                    bp.rx0 = std::min(session.dragTileX, tx);
                    bp.rx1 = std::max(session.dragTileX, tx);
                    bp.rz0 = std::min(session.dragTileZ, tz);
                    bp.rz1 = std::max(session.dragTileZ, tz);
                    bp.valid = false;
                } else {
                    bp.marks.push_back({ tx, tz, terrain.heightAt(tx + 0.5f, tz + 0.5f) + 0.05f, 2, true });
                }
            }
        }
        if (bp.on && propInfo(session.buildPick.kind).claimsLand) {
            bp.ringR = CLAIM_RADIUS;
            bp.ringTone = bp.valid ? 1 : 2;
        }
        // A Campfire being placed: its own claim, unless it stands in its faction's Altar claim (which it then adds nothing to)
        if (bp.on && session.buildPick.kind == PropKind::Campfire) {
            const Claim* home = claimAt(claims, bp.x, bp.z, FACTION_PLAYER);
            if (!home || home->camp) {
                bp.ringR = CAMP_CLAIM_RADIUS;
                bp.ringTone = bp.valid ? 1 : 2;
            }
        }
        // A Bedroll being placed: the shelter it needs, a Campfire's reach (the camps' and Altars' claims are shown too)
        if (bp.on && propInfo(session.buildPick.kind).needsCamp) {
            bp.ringR = CAMP_CLAIM_RADIUS;
            bp.ringTone = bp.valid ? 1 : 2;
            // The campfires' rings are kept until the props change, or for a moment (a claim can change without one)
            const Uint64 now = SDL_GetTicks();
            if (!campRingsValid || campRingsProps != world.revision<Prop>() || campRingsOwners != world.revision<Owner>() ||
                campRingsBlueprints != world.revision<Blueprint>() || now - campRingsTick >= 250) {
                campRings.clear();
                for (ObjectId e : world.view<Prop, Transform>()) {
                    if (world.get<Prop>(e)->kind != PropKind::Campfire || world.has<Blueprint>(e)) continue;
                    if (const Owner* own = world.get<Owner>(e); own && own->faction != FACTION_PLAYER) continue;
                    if (claimOf(claims, e)) continue;
                    const Transform* t = world.get<Transform>(e);
                    campRings.push_back({ t->x, t->z, CAMP_CLAIM_RADIUS });
                }
                campRingsValid = true;
                campRingsProps = world.revision<Prop>();
                campRingsOwners = world.revision<Owner>();
                campRingsBlueprints = world.revision<Blueprint>();
                campRingsTick = now;
            }
            bp.otherRings.insert(bp.otherRings.end(), campRings.begin(), campRings.end());
        }
        // Placing a Perimeter Wall or Gate: the Perimeters you have, faintly
        if (placing && propInfo(session.buildPick.kind).perimeter) {
            for (const Claim& c : claims) {
                if (c.owner != FACTION_PLAYER || c.camp || !world.has<Prop>(c.altar)) continue;
                for (const auto& [x, z] : perimeterOf(world, c.altar)) {
                    bp.marks.push_back({ x, z, terrain.heightAt(x + 0.5f, z + 0.5f) + 0.1f, inPerimeterCore(world, c.altar, x, z) ? 6 : 4 });
                }
            }
        }
        updatePerimeter();
        updateDiplomatChat();
        if (perim.active && screen == Screen::Playing) perimeterPreview(bp, bmx, bmy);
        if (perimShowAltar != NO_OBJECT) {
            if (SDL_GetTicks() >= perimShowUntil || !world.has<Prop>(perimShowAltar)) {
                perimShowAltar = NO_OBJECT;
            } else {
                for (const auto& [x, z] : perimeterOf(world, perimShowAltar)) {
                    bp.marks.push_back({ x, z, terrain.heightAt(x + 0.5f, z + 0.5f) + 0.12f, inPerimeterCore(world, perimShowAltar, x, z) ? 5 : 3 });
                }
                for (const Claim& c : claims) {
                    if (c.altar != perimShowAltar) continue;
                    bp.ringR = c.radius;
                    bp.ringTone = 3;
                    bp.x = c.x;
                    bp.z = c.z;
                }
            }
        }
        // Hovering an Altar, or a campfire's claim: its ring, with the others around it
        ObjectId hoverAltar = NO_OBJECT;
        if (!placing && !perim.active && screen == Screen::Playing && !panelOpen && !mapOpen && !mouseOverPanels()) {
            for (ObjectId e : propsAt(bmx, bmy)) {
                const Claim* c = claimOf(claims, e);
                if (!c) continue;
                bp.ringR = c->radius;
                bp.ringTone = 3;
                bp.x = c->x;
                bp.z = c->z;
                hoverAltar = e;
                break;
            }
        }
        if (bp.ringR > 0.0f) {
            for (const Claim& c : claims) {
                if (c.altar != hoverAltar) bp.otherRings.push_back({ c.x, c.z, c.radius });
            }
        }
        if (bpEdit.active) {
            // The plan's box, marked on the ground by its edge: made again only when its size changes
            if (bpBoxW != bpEdit.w || bpBoxD != bpEdit.d || bpBoxMarks.empty()) {
                bpBoxW = bpEdit.w;
                bpBoxD = bpEdit.d;
                bpBoxMarks.clear();
                for (int i = 0; i < bpEdit.w; ++i) {
                    for (int j = 0; j < bpEdit.d; ++j) {
                        if (i != 0 && j != 0 && i != bpEdit.w - 1 && j != bpEdit.d - 1) continue;
                        bpBoxMarks.push_back(BuildPreview::Mark{ BLUEPRINT_CORNER + i, BLUEPRINT_CORNER + j, 0.02f, 0, true });
                    }
                }
            }
            bp.marks.insert(bp.marks.end(), bpBoxMarks.begin(), bpBoxMarks.end());
            // The plan's front, its +x side: the same arrow a plan shows when it is placed, so the plan is drawn facing the way it will
            bp.arrow = true;
            bp.arrowX = (float)(BLUEPRINT_CORNER + bpEdit.w) + 1.6f;
            bp.arrowZ = (float)BLUEPRINT_CORNER + (float)bpEdit.d * 0.5f;
            bp.arrowDX = 1.0f;
            bp.arrowDZ = 0.0f;
        }
        // A Building Blueprint taken up from the Build tab: its foundation under the pointer
        if (planPick.active && screen == Screen::Playing && !panelOpen && !mapOpen && session.dialogueUnit == NO_OBJECT && !mouseOverPanels()) {
            previewPlanPick(bp, claims);
        }
        if (mapEditing && screen == Screen::Playing) mapEditorPreview(bp);
        else if (editing && screen == Screen::Playing) editorSpawnMarks(bp);
        renderer.setBuildPreview(std::move(bp));
        renderer.setBuildSelected(session.buildPick);
    }
}
