// A song on the plant: import, choice of snippets, crossing ("song." commands). docs/song-seed.md
#include "PluginProcessor.h"

using namespace km;

namespace {
juce::var r3(double v) { return std::round(v * 1000.0) / 1000.0; }
juce::String txt(const char* s) { return juce::String::fromUTF8(s); }
}  // namespace

// Everything of the sound seed that changes the notes or snippets of the slot.
juce::String KeimlingProcessor::songPart() const {
    if (seed.song.isEmpty()) return {};
    juce::String s = seed.song + juce::String(juce::int64(seed.branchSeed));
    for (const auto& a : seed.ast) s << "|" << a.snippet << "," << a.t << "," << a.level << "," << int(a.on);
    return s;
}

std::shared_ptr<const Body> KeimlingProcessor::bodyFor(const song::SongPtr& s, const juce::String& snippet, int branch, juce::uint32 branchSeed) {
    const auto* sn = s->find(snippet);
    if (sn == nullptr) return nullptr;
    const auto m = song::matchFor(*s, sn->role, branch, branchSeed);
    const auto* partner = s->best(m.partner);
    if (partner == sn) partner = nullptr;
    const auto key = s->uuid + "|" + snippet + "|" + (partner ? partner->id : juce::String()) + "|" + juce::String(m.twist);
    {
        std::lock_guard<std::mutex> lock(buildMutex_);
        for (const auto& h : bodies_)
            if (h.key == key) return h.body;
    }
    auto body = song::makeBody(*s, *sn, partner, m.twist);
    std::lock_guard<std::mutex> lock(buildMutex_);
    bodies_.push_back({key, body});
    return body;
}

juce::var KeimlingProcessor::songVar() const {
    auto* o = new juce::DynamicObject();
    const auto st = import_.state();
    auto* im = new juce::DynamicObject();
    im->setProperty("busy", st.busy);
    im->setProperty("what", st.what);
    im->setProperty("part", r3(double(st.part)));
    im->setProperty("error", st.error);
    im->setProperty("n", st.count);
    o->setProperty("import", juce::var(im));
    o->setProperty("supported", song::Nets::supported());
    o->setProperty("ready", song::Nets::ready());
    o->setProperty("download", song::Nets::downloadSize());
    o->setProperty("uuid", seed.song);
    if (seed.song.isEmpty()) return juce::var(o);
    const auto s = song::load(seed.song);
    o->setProperty("missing", s == nullptr);
    if (!s) return juce::var(o);
    o->setProperty("name", s->name);
    o->setProperty("bpm", r3(s->bpm));
    juce::Array<juce::var> roles, list;
    for (int r = 0; r < song::numRoles; ++r) {
        auto* x = new juce::DynamicObject();
        x->setProperty("name", txt(song::roleName(r)));
        x->setProperty("n", int(std::count_if(s->snippets.begin(), s->snippets.end(), [r](const auto& q) { return q.role == r; })));
        roles.add(juce::var(x));
    }
    o->setProperty("roles", roles);
    for (int b = 0; b < kAst; ++b) {
        const auto& a = seed.ast[size_t(b)];
        auto* x = new juce::DynamicObject();
        const auto* sn = s->find(a.snippet);
        x->setProperty("snippet", sn ? a.snippet : juce::String());
        if (sn) {
            const auto m = song::matchFor(*s, sn->role, b, seed.branchSeed);
            x->setProperty("role", sn->role);
            x->setProperty("note", sn->note);
            x->setProperty("partner", txt(song::roleName(m.partner)));
            x->setProperty("twist", txt(song::twistName(m.twist)));
            x->setProperty("t", r3(double(a.t)));
            x->setProperty("level", r3(double(a.level)));
            x->setProperty("on", a.on);
        }
        list.add(juce::var(x));
    }
    o->setProperty("ast", list);
    return juce::var(o);
}

void KeimlingProcessor::takeSong() {
    const auto st = import_.state();
    if (st.count == importSeen_) return;
    importSeen_ = st.count;
    ++version;
    if (st.error.isNotEmpty()) { tell(st.error); return; }
    if (const auto s = song::load(st.uuid)) {
        plantSong(s);
        tell(txt("„") + s->name + txt("“ sitzt auf den Ästen. Rechtsklick auf einen Ast zeigt seine Schnipsel."));
    }
}

// Each role on a branch of its own. Bass, pad and arpeggio of Keimling take over their snippets, chords and voice
// play their own rhythm, the rest waits until somebody switches it on.
void KeimlingProcessor::plantSong(const song::SongPtr& s) {
    using namespace song;
    remember({}, true);  // one undo step for sound and harmony together
    pushHistory();
    seed.song = s->uuid;
    std::array<bool, numRoles> has{};
    for (int r = 0; r < numRoles; ++r) {
        auto& a = seed.ast[size_t(r)];
        a = {};
        for (const auto& q : s->snippets)
            if (q.role == r) { a.snippet = q.id; break; }  // best first
        has[size_t(r)] = a.snippet.isNotEmpty();
        a.on = has[size_t(r)] && (r == Chords || r == Voice);
        if (r == Voice) a.t = 0.0f;
    }
    dirty = true;
    changed();
    const auto key = keyOf(*s);
    editHarmony("song", [&](HSeed& h) {
        h.genome[keimling::gene::Key] = (float(key.pc) + 0.5f) / 12.0f;
        const auto scale = key.minor ? keimling::ScaleType::NaturalMinor : keimling::ScaleType::Major;
        h.genome[keimling::gene::Scale] = (float(int(scale)) + 0.5f) / float(int(keimling::ScaleType::Count));
        h.fixedChords.clear();
        const std::pair<int, int> layers[] = {{0, Bass}, {1, Pad}, {2, Lead}};
        for (const auto& [layer, role] : layers)
            if (has[size_t(role)]) h.layerSounds[size_t(layer)] = "ast:" + std::to_string(role + 1) + ":0.10";
    });
    settle(soundSlot_);  // a new plant, not new chords for the old one
    hHistory_[size_t(soundSlot_)].lastTag = {};
    if (!trackMode()) setParam("tempo", float(juce::jlimit(40.0, 240.0, s->bpm)));
}

juce::var KeimlingProcessor::songCommand(const juce::String& name, const juce::var& a, bool& handled) {
    handled = true;
    auto ok = [this] {
        dirty = true;
        changed();
        return stateVar();
    };
    if (name == "song.state") return songVar();
    if (name == "song.import") {
        if (import_.state().busy) return songVar();
        if (auto* paths = a["paths"].getArray()) {
            juce::Array<juce::File> f;
            for (const auto& p : *paths)
                if (juce::File::isAbsolutePath(p.toString())) f.add(juce::File(p.toString()));
            if (f.isEmpty()) return false;
            import_.start(f);
            return songVar();
        }
        chooser_ = std::make_unique<juce::FileChooser>(txt("Lied oder fertige Spuren wählen"),
                                                       juce::File::getSpecialLocation(juce::File::userMusicDirectory),
                                                       "*.wav;*.mp3;*.flac;*.aif;*.aiff;*.ogg;*.m4a");
        using F = juce::FileBrowserComponent;
        chooser_->launchAsync(F::openMode | F::canSelectFiles | F::canSelectMultipleItems, [this](const juce::FileChooser& c) {
            if (c.getResults().isEmpty()) return;
            import_.start(c.getResults());
            ++version;
        });
        return songVar();
    }
    if (name == "song.cancel") { import_.cancel(); ++version; return songVar(); }
    if (name == "song.list") {
        juce::Array<juce::var> out;
        for (const auto& e : song::list()) {
            auto* x = new juce::DynamicObject();
            x->setProperty("uuid", e.uuid);
            x->setProperty("name", e.name);
            x->setProperty("n", e.count);
            x->setProperty("time", e.time);
            out.add(juce::var(x));
        }
        return out;
    }
    if (name == "song.use") {
        const auto id = a["uuid"].toString();
        const auto s = isValidUuid(id) ? song::load(id) : nullptr;
        if (!s) return false;
        plantSong(s);
        return stateVar();
    }
    if (name == "song.remove") {
        const auto id = a["uuid"].toString();
        return isValidUuid(id) && id != seed.song && song::remove(id);
    }
    if (name == "song.drop") {  // back to a plant without a song
        pushHistory();
        seed.song = {};
        seed.ast = {};
        return ok();
    }

    const auto s = seed.song.isNotEmpty() ? song::load(seed.song) : nullptr;
    if (!s) return false;
    if (name == "song.snips") {
        const int role = juce::jlimit(0, int(song::numRoles) - 1, int(a["role"]));
        juce::Array<juce::var> out;
        for (const auto& q : s->snippets) {
            if (q.role != role) continue;
            auto* x = new juce::DynamicObject();
            x->setProperty("id", q.id);
            x->setProperty("note", q.note);
            x->setProperty("sec", r3(q.seconds()));
            x->setProperty("q", r3(double(q.quality)));
            x->setProperty("loop", q.loopA >= 0);
            juce::Array<juce::var> w;
            for (const float v : q.wave) w.add(juce::roundToInt(v * 100.0f));
            x->setProperty("wave", w);
            out.add(juce::var(x));
        }
        return out;
    }
    const int b = juce::jlimit(0, kAst - 1, int(a["b"]));
    auto& ast = seed.ast[size_t(b)];
    if (name == "song.hear") {
        const auto id = a.hasProperty("id") ? a["id"].toString() : ast.snippet;
        auto body = bodyFor(s, id, b, seed.branchSeed);
        if (!body) return false;
        {
            const juce::SpinLock::ScopedLockType lock(previewLock_);
            previewBody_.swap(body);
            previewCross_ = juce::jlimit(0.0f, 1.0f, float(double(a["t"])));
        }
        ++previewId_;
        return true;
    }
    if (name == "song.quiet") {
        std::shared_ptr<const Body> none;
        {
            const juce::SpinLock::ScopedLockType lock(previewLock_);
            previewBody_.swap(none);
        }
        ++previewId_;
        return true;
    }
    if (name == "song.set") {
        if (!bool(a["drag"])) pushHistory();
        if (a.hasProperty("snippet")) {
            const auto id = a["snippet"].toString();
            if (id.isNotEmpty() && s->find(id) == nullptr) return false;
            if (ast.snippet.isEmpty() && id.isNotEmpty()) ast.on = true;  // an empty branch starts to play
            ast.snippet = id;
            if (id.isEmpty()) ast.on = false;
        }
        if (a.hasProperty("t")) ast.t = juce::jlimit(0.0f, 1.0f, float(double(a["t"])));
        if (a.hasProperty("level")) ast.level = juce::jlimit(0.0f, 1.0f, float(double(a["level"])));
        if (a.hasProperty("on")) ast.on = bool(a["on"]) && ast.snippet.isNotEmpty();
        return ok();
    }
    handled = false;
    return {};
}
