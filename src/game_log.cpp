#include "game_log.h"
#include <iterator>
#include "components.h"

LogWho npcOnly(World& w, ObjectId a, ObjectId b) {
    const bool yours = (a != NO_OBJECT && w.has<Commandable>(a)) || (b != NO_OBJECT && w.has<Commandable>(b));
    return LogWho(!yours, a != NO_OBJECT ? a : b);
}

LogLine makeLogLine(World& w, const std::string& text, LogKind kind, LogWho who, Tint tint) {
    LogLine ln{ text, tint, kind, who.npc };
    if (who.at != NO_OBJECT) {
        if (const Transform* t = w.get<Transform>(who.at)) {
            ln.located = true;
            ln.x = t->x;
            ln.y = t->y;
            ln.z = t->z;
            ln.storey = storeyOf(w, who.at);
        }
    }
    return ln;
}

void GameLog::say(const std::string& text) {
    spoken.push_back(LogLine{ text, Tint::Gray, LogKind::Other });
    if (spoken.size() > LOG_LIMIT) spoken.erase(spoken.begin());
}

std::vector<const LogLine*> infoLines(const GameLog& log, int tab, const LogFilter& f) {
    std::vector<const LogLine*> out;
    if (tab == 2 || tab == 4) return out;   // Time and Speed have no lines
    if (tab == 0) {
        for (const LogLine& ln : log.spoken) out.push_back(&ln);
        return out;
    }
    if (tab == 3) {
        for (const LogLine& ln : log.diplomats) out.push_back(&ln);
        return out;
    }
    for (const LogLine& ln : log.lines) {
        if (ln.npc && !f.on[(int)LogKind::Npc]) continue;
        if (ln.kind == LogKind::Other || f.on[(int)ln.kind]) out.push_back(&ln);
    }
    if (out.size() > LOG_LIMIT) out.erase(out.begin(), out.begin() + (out.size() - LOG_LIMIT));
    return out;
}

size_t infoLineCount(const GameLog& log, int tab, const LogFilter& f) {
    if (tab == 2 || tab == 4) return 0;
    if (tab == 0) return log.spoken.size();
    if (tab == 3) return log.diplomats.size();
    size_t n = 0;
    for (const LogLine& ln : log.lines) {
        if (ln.npc && !f.on[(int)LogKind::Npc]) continue;
        if (ln.kind == LogKind::Other || f.on[(int)ln.kind]) ++n;
    }
    return std::min(n, LOG_LIMIT);
}

Tint tintFor(World& w, ObjectId attacker, ObjectId target) {
    if (w.has<Commandable>(attacker) && w.has<Hostile>(target)) return Tint::Green;
    if (w.has<Hostile>(attacker) && w.has<Commandable>(target)) return Tint::Red;
    return Tint::Gray;
}

void GameLog::add(const std::string& text, Tint tint, LogKind kind, bool npc) {
    add(LogLine{ text, tint, kind, npc });
}

void GameLog::add(const LogLine& line) {
    const LogKind bucket = line.npc ? LogKind::Npc : line.kind;
    size_t back = 0;
    for (auto it = lines.rbegin(); it != lines.rend() && back < LOG_MERGE_BACK; ++it) {
        if ((it->npc ? LogKind::Npc : it->kind) != bucket) continue;
        ++back;
        if (it->text != line.text || it->kind != line.kind || it->tint != line.tint || it->replay != line.replay) continue;
        LogLine merged = line;
        merged.repeats = it->repeats + line.repeats;
        lines.erase(std::next(it).base());
        lines.push_back(merged);
        return;
    }
    lines.push_back(line);
    if (++kindCount[(int)bucket] > LOG_LIMIT) {
        for (auto it = lines.begin(); it != lines.end(); ++it) {
            if ((it->npc ? LogKind::Npc : it->kind) == bucket) {
                lines.erase(it);
                break;
            }
        }
        --kindCount[(int)bucket];
    }
}
