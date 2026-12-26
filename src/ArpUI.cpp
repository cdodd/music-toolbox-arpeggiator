// The display. Extra width is shared between the controls, and extra height goes to the piano roll.
#include "ArpPlugin.hpp"
#include "ChordNames.hpp"
#include "NoteNames.hpp"
#include "Window.hpp"
#include <algorithm>
#include <cmath>
#include <functional>
#include <initializer_list>
#include <string>
#include <utility>
#include <vector>

START_NAMESPACE_DISTRHO

namespace {

constexpr double kTiny = 1e-6;

constexpr uint32_t kAccent = 0xF2C14E, kPale = 0xFFF0C9, kQuiet = 0x9D7F39, kBlue = 0x5FA8D3;

const char* const kLengthNames[kNumNoteLengths] = {"Short", "Normal", "Legato", "Ring"};
const char* const kBassNames[kNumBassModes] = {"Off", "Root", "+ 5th", "Chord"};
const char* const kStartNames[2] = {"Restart on key", "Lock to bars"};

// A note in the piano roll
struct Shown {
    double on, off;
    int pitch;
    float level;        // 0 to 1
    bool bass, accent;
};

}  // namespace

class ArpUI : public PluginWindow {
public:
    ArpUI()
        : PluginWindow(kAccent),
          fEngine(static_cast<ArpPlugin*>(getPluginInstancePointer())->engine),
          fView(&fEngine.view())
    {
        for (uint32_t i = 0; i < kParamCount; ++i)
            fValues[i] = kParameters[i].first;
        fNotes.reserve(Engine::kLogSize * 2);
        fRows.reserve(128);
    }

protected:
    // ---- Host events

    void parameterChanged(uint32_t index, float value) override
    {
        if (index >= kParamCount)
            return;
        fValues[index] = int(std::lround(value));
        repaint();
    }

    // Redraws only when something on show has changed
    void uiIdle() override
    {
        const EngineView before = *fView;            // the engine reuses it once view() is called again
        const double headBefore = fHead;
        fView = &fEngine.view();
        movePlayhead();
        const EngineView& v = *fView;
        const bool chordChanged = v.live != before.live || v.chordCount != before.chordCount || v.root != before.root
                                  || !std::equal(v.chord, v.chord + v.chordCount, before.chord);
        const bool rollChanged = v.playing != before.playing || v.logged != before.logged
                                 || ((v.live || v.playing) && fHead != headBefore);
        if (chordChanged || (rollChanged && fPicker == kPickNothing))
            repaint();
    }

    // ---- Mouse and keyboard

    bool onMouse(const MouseEvent& ev) override
    {
        if (ev.button != kMouseButtonLeft)
            return false;
        trackMouse(ev.pos);
        if (ev.press) {
            const bool doubleClick = isDoubleClick(ev.time);
            finishTyping(true);
            press(doubleClick);
        } else {
            release();
        }
        updateCursor();
        repaint();
        return true;
    }

    bool onMotion(const MotionEvent& ev) override
    {
        trackMouse(ev.pos);
        if (fDrag == kParamSwing || fDrag == kParamHumanise)
            dragSlider();
        else if (fDrag != kParamCount)
            dragNumber();
        updateCursor();
        repaint();
        return true;
    }

    bool onScroll(const ScrollEvent& ev) override
    {
        trackMouse(ev.pos);
        const int steps = scrollSteps(ev);
        if (steps == 0 || fDrag != kParamCount)
            return true;
        finishTyping(true);
        if (over(selector(kParamPattern)))
            step(kParamPattern, -steps);
        else if (over(selector(kParamRhythm)))
            step(kParamRhythm, -steps);
        else if (over(sliderArea(kParamSwing)))
            setSwing(shownSwing() + steps * 5);
        else if (over(sliderArea(kParamHumanise)))
            change(kParamHumanise, value(kParamHumanise) + steps * 5);
        else
            for (const ParameterId id : kNumbers)
                if (over(numberBox(id)))
                    change(id, value(id) + steps);
        return true;
    }

    bool onKeyboard(const KeyboardEvent& ev) override
    {
        if (fTyping == kParamCount)
            return false;                            // the keys belong to the host
        if (!ev.press)
            return true;
        if (ev.key == kKeyEnter || ev.key == kKeyTab)
            finishTyping(true);
        else if (ev.key == kKeyEscape)
            finishTyping(false);
        else if ((ev.key == kKeyBackspace || ev.key == kKeyDelete) && !fTyped.empty())
            fTyped.pop_back();
        repaint();
        return true;
    }

    bool onCharacterInput(const CharacterInputEvent& ev) override
    {
        if (fTyping == kParamCount)
            return false;
        if (ev.character >= '0' && ev.character <= '9' && fTyped.size() < 6) {
            fTyped += char(ev.character);
            repaint();
        }
        return true;
    }

    void uiFocus(bool focus, CrossingMode) override
    {
        if (!focus)
            finishTyping(true);
    }

    // ---- Drawing

    bool dragging() const override { return fDrag != kParamCount; }

    void draw() override
    {
        drawHeader();
        if (fPicker == kPickNothing)
            drawRoll();
        else
            drawPicker();
        drawSelector(kParamPattern);
        drawSelector(kParamRhythm);
        drawChoices();
        drawSliders();
        for (const ParameterId id : kNumbers)
            drawNumber(id);
    }

private:
    static constexpr ParameterId kNumbers[] = {kParamSeed, kParamArpChannel, kParamBassChannel, kParamLookahead};
    static constexpr ParameterId kPickNothing = kParamCount;

    // ---- Values

    int value(ParameterId id) const { return fValues[id]; }

    void change(ParameterId id, int v)
    {
        v = std::clamp(v, kParameters[id].low, kParameters[id].high);
        if (v == fValues[id])
            return;
        fValues[id] = v;
        const bool inGesture = id == fDrag;
        if (!inGesture)
            editParameter(id, true);
        setParameterValue(id, float(v));
        if (!inGesture)
            editParameter(id, false);
        repaint();
    }

    void step(ParameterId id, int by)                // goes round at the ends
    {
        const int count = kParameters[id].high + 1;
        change(id, ((value(id) + by) % count + count) % count);
    }

    bool manualSwing() const { return value(kParamSwingSource) != 0; }
    int shownSwing() const
    {
        return manualSwing() ? value(kParamSwing) : int(std::lround(rhythm(value(kParamRhythm)).swing * 100));
    }
    void setSwing(int percent)                       // moving the slider switches to manual
    {
        change(kParamSwing, percent);
        change(kParamSwingSource, 1);
    }

    // ---- Layout

    float extra() const { return fW - kDesignW; }
    Rect latchSwitch() const { return {fW - 110, 13, 86, 34}; }
    Rect startSwitch() const { return {fW - 352, 14, 222, 32}; }
    Rect roll() const { return {kMargin, 60, fW - 2 * kMargin, fH - 330}; }
    Rect grid() const { const Rect r = roll(); return {r.x + 52, r.y, r.w - 52, r.h}; }

    Rect selector(ParameterId id) const
    {
        const float w = (fW - 2 * kMargin - 12) / 2;
        return {id == kParamPattern ? kMargin : kMargin + w + 12, fH - 258, w, 84};
    }
    Rect previousButton(ParameterId id) const { const Rect r = selector(id); return {r.right() - 88, r.y + 24, 34, 36}; }
    Rect nextButton(ParameterId id) const { const Rect r = selector(id); return {r.right() - 48, r.y + 24, 34, 36}; }

    Rect choices(ParameterId id) const
    {
        const float speed = 330 + extra() * 0.4f, length = 256 + extra() * 0.3f, y = fH - 134;
        if (id == kParamSpeed)
            return {kMargin, y, speed, 36};
        if (id == kParamLength)
            return {kMargin + speed + 24, y, length, 36};
        const float x = kMargin + speed + length + 48;
        return {x, y, fW - kMargin - x, 36};
    }

    Rect sliderArea(ParameterId id) const            // the area that can be dragged
    {
        const float swing = 220 + extra() / 2, y = fH - 56;
        if (id == kParamSwing)
            return {kMargin, y, swing, 32};
        return {kMargin + swing + 28, y, fW - 458 - 28 - (kMargin + swing + 28), 32};
    }
    Rect ownSwingButton() const { const Rect r = sliderArea(kParamSwing); return {r.right() - 112, r.y - 26, 112, 20}; }

    Rect numberBox(ParameterId id) const
    {
        const int place = id == kParamSeed ? 0 : id == kParamArpChannel ? 1 : id == kParamBassChannel ? 2 : 3;
        return {fW - 458 + float(place) * 114, fH - 56, 92, 32};
    }

    Rect doneButton() const { const Rect r = roll(); return {r.right() - 84, r.y + 8, 76, 28}; }
    Rect tile(int i) const
    {
        const int columns = fPicker == kParamPattern ? 8 : 7, rows = fPicker == kParamPattern ? 2 : 4;
        const Rect r = roll();
        const float w = (r.w - 16 - float(columns - 1) * 6) / float(columns), h = (r.h - 50 - float(rows - 1) * 6) / float(rows);
        return {r.x + 8 + float(i % columns) * (w + 6), r.y + 42 + float(i / columns) * (h + 6), w, h};
    }

    // ---- Clicks and drags

    void press(bool doubleClick)
    {
        if (over(latchSwitch()))
            return change(kParamLatch, !value(kParamLatch));
        if (const int i = choiceAt(startSwitch(), 2); i >= 0)
            return change(kParamStart, i);

        for (const ParameterId id : {kParamPattern, kParamRhythm}) {
            if (over(previousButton(id)))
                return step(id, -1);
            if (over(nextButton(id)))
                return step(id, 1);
            if (over(selector(id))) {
                fPicker = fPicker == id ? kPickNothing : id;
                return;
            }
        }
        if (fPicker != kPickNothing && over(roll())) {
            if (over(doneButton())) {
                fPicker = kPickNothing;
                return;
            }
            for (int i = 0; i <= kParameters[fPicker].high; ++i)
                if (over(tile(i)))
                    return change(fPicker, i);       // stays open so that choices can be compared by ear
            return;
        }
        for (const ParameterId id : {kParamSpeed, kParamLength, kParamBass})
            if (const int i = choiceAt(choices(id), kParameters[id].high + 1); i >= 0)
                return change(id, i);

        if (manualSwing() && over(ownSwingButton()))
            return change(kParamSwingSource, 0);
        for (const ParameterId id : {kParamSwing, kParamHumanise}) {
            if (!over(sliderArea(id)))
                continue;
            if (doubleClick)
                return id == kParamSwing ? change(kParamSwingSource, 0) : change(id, kParameters[id].first);
            startDrag(id);
            return dragSlider();
        }
        for (const ParameterId id : kNumbers)
            if (over(numberBox(id))) {
                startDrag(id);
                fDragFrom = fMy;
                fDragValue = fPending = value(id);
                fDragged = false;
            }
    }

    void startDrag(ParameterId id)
    {
        fDrag = id;
        editParameter(id, true);
    }

    void release()
    {
        const ParameterId id = fDrag;
        if (id == kParamCount)
            return;
        const bool number = std::find(std::begin(kNumbers), std::end(kNumbers), id) != std::end(kNumbers);
        if (number && fDragged)
            change(id, fPending);
        editParameter(id, false);
        fDrag = kParamCount;
        if (number && !fDragged) {                   // a plain click: type a value
            fTyping = id;
            fTyped.clear();
            getWindow().focus();
        }
    }

    void dragSlider()
    {
        const Rect t = sliderTrack(sliderArea(fDrag));
        const int percent = int(std::lround(std::clamp((fMx - t.x) / t.w, 0.f, 1.f) * 20)) * 5;
        if (fDrag == kParamSwing)
            setSwing(percent);
        else
            change(fDrag, percent);
    }

    void dragNumber()
    {
        if (std::abs(fMy - fDragFrom) > 3)
            fDragged = true;
        if (!fDragged)
            return;
        fPending = std::clamp(fDragValue + int((fDragFrom - fMy) / 4), kParameters[fDrag].low, kParameters[fDrag].high);
        if (fDrag != kParamLookahead)                // the host has to adjust to this one, so only change it once
            change(fDrag, fPending);
    }

    void finishTyping(bool keep)
    {
        if (fTyping == kParamCount)
            return;
        const ParameterId id = fTyping;
        fTyping = kParamCount;
        if (keep && !fTyped.empty())
            change(id, std::stoi(fTyped));
        repaint();
    }

    // Arrows show what can be dragged
    void updateCursor()
    {
        MouseCursor cursor = kMouseCursorArrow;
        if (fDrag == kParamSwing || fDrag == kParamHumanise)
            cursor = kMouseCursorLeftRight;
        else if (fDrag != kParamCount)
            cursor = kMouseCursorUpDown;
        else if (over(sliderArea(kParamSwing)) || over(sliderArea(kParamHumanise)))
            cursor = kMouseCursorLeftRight;
        else if (std::any_of(std::begin(kNumbers), std::end(kNumbers), [&](ParameterId id) { return over(numberBox(id)); }))
            cursor = kMouseCursorUpDown;
        showCursor(cursor);
    }

    // ---- Header

    void drawHeader()
    {
        const float title = label(true, 16, kText, "Arpeggiator", kMargin, kHeaderY, kLeft, 200);
        float x = kMargin + title + 24;
        const float limit = startSwitch().x - 20;
        const EngineView& v = *fView;
        if (v.live) {
            const std::string name = chordName(v.chord, v.chordCount, v.root);
            if (!name.empty())
                x += label(true, 23, kAccent, name, x, 29, kLeft, 180) + 14;
            std::string notes;
            for (int i = 0; i < std::min(v.chordCount, 8); ++i)
                notes += (i ? "  " : "") + noteName(v.chord[i]);
            label(false, 13.5f, kMuted, notes, x, 31, kLeft, limit - x);
        } else {
            label(false, 13.5f, kMuted, "Play a chord to start", x, 31, kLeft, limit - x);
        }

        segments(startSwitch(), kStartNames, 2, value(kParamStart), kText, kOnAccent);

        toggle(latchSwitch(), "Latch", value(kParamLatch) != 0);
    }

    // ---- Piano roll

    // The position being heard. After a jump it waits at the new place until the sound gets there.
    void movePlayhead()
    {
        const EngineView& v = *fView;
        const double target = std::max(v.from, v.end - std::max(0.0, v.made - clockSeconds() - v.heard) * v.tempo / 60);
        if (v.jumps != fJumps || std::abs(target - fHead) > 1) {
            fJumps = v.jumps;
            fHead = target;
        } else {
            // Move with the target, easing out any error, never backwards
            const double moved = std::max(0.0, target - fAimed);
            fHead += std::max(0.0, moved + (target - fHead - moved) * 0.15);
        }
        fAimed = target;
    }

    void addNote(const Shown& n)
    {
        if (n.off > fFrom && n.on < fTo - kTiny)
            fNotes.push_back(n);
    }

    // Everything between fFrom and fTo: notes the engine has scheduled, then what is still to come,
    // worked out from where it stands. With no chord held it is all worked out, as a preview.
    void collectNotes(double origin, const Rhythm& r, double measure, const Order& order, int pattern, int bass,
                      int length, double swing)
    {
        const EngineView& v = *fView;
        fNotes.clear();
        double repeat = 0, bar = fFrom;
        int k = 0;
        uint32_t played = 0;
        if (v.live) {
            for (uint32_t i = v.logged - std::min(v.logged, uint32_t(Engine::kLogSize)); i < v.logged; ++i) {
                const LoggedNote n = fEngine.loggedNote(i);
                addNote({n.on, n.off, n.pitch, float(n.velocity) / 127, n.bass, n.accent});
            }
            repeat = v.repeat;
            k = v.step;
            played = v.played;
            bar = v.nextBar;
        }

        for (; bar < fTo - kTiny && bass != kBassOff; bar += measure) {
            const double off = bar + measure * 0.98;
            if (bass == kBassChord) {
                for (int i = 0; i < v.chordCount; ++i)
                    addNote({bar, off, v.chord[i] - 12, 0.62f, true, false});
            } else {
                const int root = v.root + (v.root < 4 ? 48 : 36);
                addNote({bar, off, root, 0.62f, true, false});
                if (bass == kBassFifth)
                    addNote({bar, off, root + 7, 0.62f, true, false});
            }
        }

        const double gate = length == kShort ? 0.35 : length == kNormal ? 0.85 : 1.0;
        for (;;) {
            const Step& s = r.steps[k];
            const double start = origin + repeat * r.bar + s.start;
            if (start >= fTo - kTiny)
                break;
            if (!s.rest) {
                const double on = swung(start, origin, swing, r.swingUnit);
                const double end = swung(start + s.beats, origin, swing, r.swingUnit);
                const double off = length == kRing ? 1e12 : on + std::max(0.05, (end - on) * gate);
                const float level = s.accent ? 0.9f : 0.68f;
                if (pattern == kPatternOff || s.stab) {
                    for (int i = 0; i < v.chordCount; ++i)
                        addNote({on, off, v.chord[i], level, false, s.accent});
                } else if (order.count > 0) {
                    addNote({on, off, order.notes[played++ % uint32_t(order.count)], level, false, s.accent});
                }
            }
            if (++k >= r.count) {
                k = 0;
                repeat += 1;
            }
        }

        // A ringing note lasts until its key is struck again. Each pitch's notes are in time order.
        double next[2][140];
        std::fill(&next[0][0], &next[0][0] + 2 * 140, 1e12);
        for (auto n = fNotes.rbegin(); n != fNotes.rend(); ++n) {
            double& struck = next[n->bass][std::clamp(n->pitch, 0, 139)];
            if (n->off > fTo)
                n->off = struck > n->on + kTiny ? std::min(fTo, struck) : fTo;
            struck = n->on;
        }
    }

    void drawRoll()
    {
        const EngineView& v = *fView;
        const Rect panel = roll(), g = grid();
        box(panel, 8, kPanel);

        // While a chord sounds, show the engine's settings as it last used them; otherwise the controls'
        const int rhythmIndex = v.live ? v.rhythm : value(kParamRhythm);
        const Rhythm r = scaled(rhythm(rhythmIndex), kSpeeds[v.live ? v.speed : value(kParamSpeed)]);
        const double measure = rhythm(rhythmIndex).bar;
        const int pattern = v.live ? v.pattern : value(kParamPattern), bass = v.live ? v.bass : value(kParamBass);
        const int length = v.live ? v.noteLength : value(kParamLength);
        const double swing = v.live ? v.swing : shownSwing() / 100.0;
        Order order = v.order;
        if (!v.live) {
            Random random;
            random.seed(uint32_t(value(kParamSeed) + 1));
            order = patternPitches(pattern, v.chord, v.chordCount, random);
        }

        // Two bars, or one pass of a slowed-down rhythm if that is longer
        const double span = std::max(measure * 2, r.bar);
        const bool moving = v.live || v.playing;
        const double now = std::max(fHead, v.origin);
        fFrom = moving ? v.origin + std::floor((now - v.origin) / span + kTiny) * span : 0;
        fTo = fFrom + span;
        collectNotes(v.live ? v.origin : fFrom, r, measure, order, pattern, bass, length, swing);

        // One row for each pitch, highest first
        fRows.clear();
        for (int i = 0; i < v.chordCount; ++i)
            fRows.push_back(v.chord[i]);
        if (pattern != kPatternOff)
            fRows.insert(fRows.end(), order.notes, order.notes + order.count);
        int low = 200, high = -100;
        for (const Shown& n : fNotes) {
            if (n.bass) {
                low = std::min(low, n.pitch);
                high = std::max(high, n.pitch);
            } else {
                fRows.push_back(n.pitch);
            }
        }
        std::sort(fRows.begin(), fRows.end(), std::greater<int>());
        fRows.erase(std::unique(fRows.begin(), fRows.end()), fRows.end());

        const float bassHeight = bass != kBassOff || high >= 0 ? 36.f : 0.f;
        const float top = g.y + 28, bottom = panel.y + panel.h - 8 - bassHeight;
        const float rowHeight = std::min(72.f, (bottom - top) / float(std::max<size_t>(1, fRows.size())));
        const float used = rowHeight * float(fRows.size()), first = top + (bottom - top - used) / 2;
        const auto across = [&](double t) { return g.x + float((t - fFrom) / span) * (g.w - 10); };
        const auto sounding = [&](const Shown& n) { return v.live && now >= n.on && now < n.off; };

        // Rows and their names
        for (size_t i = 0; i < fRows.size(); ++i) {
            const float y = first + float(i) * rowHeight;
            if (i % 2 == 0)
                box({panel.x, y, panel.w, rowHeight}, 0, 0x181A20);
            const bool lit = std::any_of(fNotes.begin(), fNotes.end(), [&](const Shown& n) { return !n.bass && n.pitch == fRows[i] && sounding(n); });
            if (rowHeight >= 13 || i % 2 == 0)
                label(lit, 12, lit ? kAccent : kMuted, noteName(fRows[i]), panel.x + 14, y + rowHeight / 2, kLeft, 36);
        }
        if (bassHeight > 0) {
            box({panel.x, bottom + 4, panel.w, bassHeight + 4}, 8, 0x1A1F27);
            label(false, 12, kBlue, "Bass", panel.x + 14, bottom + 6 + bassHeight / 2, kLeft, 36);
        }

        // Beats, with brighter bar lines
        for (int beat = 0; beat < int(std::ceil(span - kTiny)); ++beat) {
            const float x = across(fFrom + beat);
            const bool bar = beat > 0 && std::fmod(double(beat), measure) < kTiny;
            box({x - 0.5f, panel.y, 1, panel.h}, 0, bar ? kBarLine : kLine);
            label(false, 11.5f, bar || beat == 0 ? kSoft : kGrey, std::to_string(beat + 1), x + 6, panel.y + 14, kLeft, 30);
        }

        const float alpha = v.live ? 1.f : 0.45f;    // nothing held: a dimmed preview
        for (const Shown& n : fNotes) {
            const float x = across(std::max(n.on, fFrom)), w = std::max(3.f, across(std::min(n.off, fTo)) - x - 1.5f);
            if (n.bass) {
                const bool several = high > low;
                const float h = several ? std::clamp((bassHeight - 6) / float(v.chordCount) - 1, 1.5f, 5.f) : 18.f;
                const float up = several ? float(n.pitch - low) / float(high - low) : 0.5f;
                box({x, bottom + 9 + (1 - up) * (bassHeight - 9 - h), w, h}, 3, kBlue, alpha * (sounding(n) ? 1.f : 0.72f));
                continue;
            }
            const auto row = std::lower_bound(fRows.begin(), fRows.end(), n.pitch, std::greater<int>()) - fRows.begin();
            const float h = std::max(3.f, (rowHeight - 6) * (0.45f + n.level * 0.55f));
            const float y = first + (float(row) + 0.5f) * rowHeight - h / 2;
            if (sounding(n))
                box({x - 3, y - 3, w + 6, h + 6}, 6, kAccent, 0.28f);
            box({x, y, w, h}, 3.5f, sounding(n) ? 0xFFFFFF : n.accent ? kAccent : kQuiet, alpha);
        }
        if (moving)
            box({across(std::min(now, fTo)) - 1, panel.y, 2, panel.h}, 0, kText, v.live ? 1.f : 0.5f);
    }

    // ---- Pattern and rhythm

    void line(float x1, float y1, float x2, float y2, uint32_t colour, float width)
    {
        beginPath();
        moveTo(x1, y1);
        lineTo(x2, y2);
        strokePath(colour, width);
    }

    void arrow(float x1, float y1, float x2, float y2, uint32_t colour)
    {
        const float d = std::hypot(x2 - x1, y2 - y1), ux = (x2 - x1) / d, uy = (y2 - y1) / d;
        line(x1, y1, x2 - ux * 9, y2 - uy * 9, colour, 4.5f);
        const float bx = x2 - ux * 11, by = y2 - uy * 11;
        beginPath();
        moveTo(x2, y2);
        lineTo(bx - uy * 7, by + ux * 7);
        lineTo(bx + uy * 7, by - ux * 7);
        closePath();
        fillColor(rgb(colour));
        fill();
    }

    using Points = std::initializer_list<std::pair<float, float>>;

    void dots(const Points& points, uint32_t colour, float radius)
    {
        for (const auto& p : points)
            dot(p.first, p.second, radius, colour);
    }

    void polyline(const Points& points, uint32_t colour, float width)
    {
        beginPath();
        bool first = true;
        for (const auto& p : points) {
            first ? moveTo(p.first, p.second) : lineTo(p.first, p.second);
            first = false;
        }
        strokePath(colour, width);
    }

    // The pattern's movement as a sign, about 60 units high, centred on cx, cy
    void drawSign(int pattern, float cx, float cy, float size)
    {
        save();
        translate(cx, cy);
        scale(size, size);
        translate(0, -30);
        if (twoOctaves(pattern))
            for (int i = 0; i < 5; ++i)              // a dashed line between the octaves
                box({float(i) * 12 - 30, 29, 8, 2}, 1, kGrey);
        switch (pattern) {
        case kPatternOff:
            for (int i = 0; i < 4; ++i)
                box({-26, 2 + float(i) * 16, 52, 8}, 2.5f, kAccent);
            break;
        case kPatternUp:
            arrow(-20, 52, 20, 8, kAccent);
            break;
        case kPatternDown:
            arrow(-20, 8, 20, 52, kAccent);
            break;
        case kPatternUpDown:
            line(-26, 50, 0, 10, kAccent, 4.5f);
            arrow(0, 10, 26, 50, kAccent);
            break;
        case kPatternDownUp:
            line(-26, 10, 0, 50, kAccent, 4.5f);
            arrow(0, 50, 26, 10, kAccent);
            break;
        case kPatternUp2:
            line(-24, 56, -3, 33, kAccent, 4.5f);
            arrow(3, 27, 24, 3, kPale);
            break;
        case kPatternDown2:
            line(-24, 4, -3, 27, kPale, 4.5f);
            arrow(3, 33, 24, 57, kAccent);
            break;
        case kPatternUpDown2:
            line(-28, 56, -15, 34, kAccent, 4.5f);
            arrow(15, 34, 28, 57, kAccent);
            polyline({{-12, 27}, {0, 6}, {12, 27}}, kPale, 4.5f);
            break;
        case kPatternBounce:                         // the same notes as outside-in, so the same sign
        case kPatternOutsideIn:
            line(-22, 3, 22, 3, kGrey, 4.5f);
            line(-22, 57, 22, 57, kGrey, 4.5f);
            arrow(0, 3, 0, 24, kAccent);
            arrow(0, 57, 0, 36, kAccent);
            break;
        case kPatternRootPedal:
            line(-30, 54, 30, 54, kGrey, 4.5f);
            arrow(-22, 54, -22, 36, kAccent);
            arrow(0, 54, 0, 21, kAccent);
            arrow(22, 54, 22, 6, kAccent);
            break;
        case kPatternInsideOut:
            line(-22, 30, 22, 30, kGrey, 4.5f);
            arrow(0, 23, 0, 3, kAccent);
            arrow(0, 37, 0, 57, kAccent);
            break;
        case kPatternSkip:
            dot(-27, 50, 5, kAccent);
            arrow(-27, 50, -5, 20, kAccent);
            dot(5, 40, 5, kAccent);
            arrow(5, 40, 27, 10, kAccent);
            break;
        case kPatternAlberti: {
            const Points notes = {{-27, 52}, {-9, 10}, {9, 31}, {27, 10}};
            polyline(notes, kAccent, 3.5f);
            dots(notes, kAccent, 5);
            break;
        }
        case kPatternRandom:
            polyline({{-28, 14}, {-14, 14}, {12, 46}}, kAccent, 4.5f);
            arrow(12, 46, 28, 46, kAccent);
            polyline({{-28, 46}, {-14, 46}, {12, 14}}, kAccent, 4.5f);
            arrow(12, 14, 28, 14, kAccent);
            break;
        case kPatternRandomWalk: {
            const Points notes = {{-32, 50}, {-20, 34}, {-10, 42}, {2, 20}, {12, 32}, {22, 10}, {32, 22}};
            polyline(notes, kGrey, 2.5f);
            dots(notes, kAccent, 4.5f);
            break;
        }
        }
        restore();
    }

    // A pattern as a grid: a column for each step and a row for each note of a four-note chord, with
    // the octave above paler. The random ones show one typical order over all the possible notes.
    void drawSteps(int pattern, const Rect& r, bool selected, bool hovered)
    {
        static const int8_t kTypicalRandom[] = {2, 0, 3, 1}, kTypicalWalk[] = {0, 1, 2, 1, 2, 3, 2, 1};
        Random random;
        Order order = patternOrder(pattern, 4, random);
        if (pattern == kPatternRandom)
            std::copy(std::begin(kTypicalRandom), std::end(kTypicalRandom), order.notes);
        else if (pattern == kPatternRandomWalk)
            std::copy(std::begin(kTypicalWalk), std::end(kTypicalWalk), order.notes);

        const uint32_t main = selected ? kOnAccent : kAccent, above = selected ? 0x6B4E0B : kPale;
        const uint32_t possible = selected ? 0xC99E3A : 0x60563F, lane = selected ? 0xDDAE40 : hovered ? 0x4A505C : 0x363B45;
        const bool two = twoOctaves(pattern);
        const int rows = two ? 8 : 4;
        const float gap = two ? 1.5f : 2.5f, split = two ? 3.f : 0.f;
        const float w = (r.w + gap) / float(order.count), h = (r.h + gap - split) / float(rows);
        const auto cell = [&](int column, int row, float width) {
            return Rect{r.x + float(column) * w, r.y + r.h - float(row + 1) * h + gap - (row > 3 ? split : 0), width, h - gap};
        };
        for (int i = 0; i < rows; ++i)
            box(cell(0, i, r.w), 1.5f, pattern == kPatternOff ? main : lane);
        if (pattern == kPatternOff)
            return;
        for (int i = 0; i < order.count; ++i) {
            if (pattern >= kPatternRandom)
                for (int j = 0; j < 4; ++j)
                    box(cell(i, j, w - gap), 1.5f, possible);
            const int note = order.notes[i];
            box(cell(i, note, w - gap), 1.5f, note > 3 ? above : main);
        }
    }

    void drawRhythm(int index, const Rect& r, uint32_t colour)
    {
        const Rhythm& source = rhythm(index);
        for (int i = 0; i < source.count; ++i) {
            const Step& s = source.steps[i];
            if (s.rest)
                continue;
            const float h = s.accent ? r.h : r.h * 0.55f;
            box({r.x + float(s.start / source.bar) * r.w, r.y + r.h - h, std::max(1.5f, float(s.beats / source.bar) * r.w - 2), h}, 1.5f, colour);
        }
    }

    void drawSelector(ParameterId id)
    {
        const Rect r = selector(id), previous = previousButton(id), next = nextButton(id);
        const bool pattern = id == kParamPattern, open = fPicker == id;
        box(r, 8, open || (hot(r) && !hot(previous) && !hot(next)) ? kCardHover : kCard);
        if (open)
            box({r.x + 12, r.y, r.w - 24, 2}, 1, kAccent);
        if (pattern)
            drawSign(value(id), r.x + 62, r.cy(), 0.92f);
        else
            drawRhythm(value(id), {r.x + 18, r.cy() - 17, 108, 34}, kAccent);
        const float x = r.x + (pattern ? 122.f : 146.f), room = previous.x - 14 - x;
        label(false, 12.5f, kMuted, pattern ? "Pattern: which note" : "Rhythm: when", x, r.cy() - 14, kLeft, room);
        label(true, 20, kText, pattern ? kPatternNames[value(id)] : kRhythmNames[value(id)], x, r.cy() + 11, kLeft, room);
        arrowButton(previous, kPointLeft, kHover, kTrack);
        arrowButton(next, kPointRight, kHover, kTrack);
    }

    void drawPicker()
    {
        const Rect r = roll(), done = doneButton();
        const bool pattern = fPicker == kParamPattern;
        box(r, 8, kPanel);
        label(true, 14, kText, pattern ? "Choose a pattern" : "Choose a rhythm", r.x + 14, r.y + 22, kLeft, 200);
        box(done, 6, hot(done) ? kTrack : kHover);
        label(false, 13, kText, "Done", done.cx(), done.cy(), kCentre, done.w);
        for (int i = 0; i <= kParameters[fPicker].high; ++i) {
            const Rect t = tile(i);
            const bool selected = i == value(fPicker), hovered = hot(t);
            const uint32_t textColour = selected ? kOnAccent : kText;
            box(t, 6, selected ? kAccent : hovered ? kHover : kCard);
            if (pattern)
                drawSteps(i, {t.x + 11, t.y + 11, t.w - 22, t.h - 42}, selected, hovered);
            else
                drawRhythm(i, {t.x + 9, t.y + 8, t.w - 18, t.h - 34}, selected ? kOnAccent : kAccent);
            label(selected, 12, textColour, pattern ? kPatternShortNames[i] : kRhythmNames[i],
                  t.x + (pattern ? 11.f : 9.f), t.y + t.h - (pattern ? 16.f : 13.f), kLeft, t.w - 18);
        }
    }

    // ---- Controls

    void drawChoices()
    {
        caption("Speed", choices(kParamSpeed));
        caption("Note length", choices(kParamLength));
        caption("Bass line", choices(kParamBass));
        segments(choices(kParamSpeed), kSpeedNames, kNumSpeeds, value(kParamSpeed), kAccent, kOnAccent);
        segments(choices(kParamLength), kLengthNames, kNumNoteLengths, value(kParamLength), kAccent, kOnAccent);
        const bool on = value(kParamBass) != kBassOff;
        segments(choices(kParamBass), kBassNames, kNumBassModes, value(kParamBass), on ? kBlue : kTrack, on ? kOnAccent : kText);
    }

    void drawSlider(ParameterId id, const char* name, int percent, bool active)
    {
        slider(sliderArea(id), name, std::to_string(percent) + "%", float(percent) / 100, fDrag == id, active);
    }

    void drawSliders()
    {
        const Rect own = ownSwingButton();
        drawSlider(kParamSwing, "Swing", shownSwing(), manualSwing());
        label(false, 12.5f, manualSwing() ? (hot(own) ? kPale : kAccent) : kGrey, manualSwing() ? "Use rhythm's own" : "From rhythm",
              own.right(), own.cy(), kRight, own.w);
        drawSlider(kParamHumanise, "Humanise", value(kParamHumanise), true);
    }

    void drawNumber(ParameterId id)
    {
        const char* const name = id == kParamSeed ? "Seed" : id == kParamArpChannel ? "Arp channel"
                                 : id == kParamBassChannel ? "Bass channel" : "Lookahead";
        const Rect r = numberBox(id);
        const bool typing = fTyping == id;
        caption(name, r);
        box(r, 6, typing || fDrag == id ? kHover : hot(r) ? 0x343841 : kField);
        const int shown = fDrag == id && fDragged ? fPending : value(id);
        const std::string str = typing && !fTyped.empty() ? fTyped : std::to_string(shown);
        const float width = label(false, 13.5f, typing && fTyped.empty() ? kGrey : kText, str, r.x + 11, r.cy(), kLeft, r.w - 20);
        if (typing)
            box({r.x + 11 + (fTyped.empty() ? -2.f : width + 1), r.y + 8, 1.5f, r.h - 16}, 0, kAccent);
        if (*kParameters[id].unit)
            label(false, 12, kGrey, kParameters[id].unit, r.right() - 11, r.cy(), kRight, 24);
    }

    // ---- State

    Engine& fEngine;
    const EngineView* fView;
    int fValues[kParamCount] = {};
    ParameterId fPicker = kPickNothing;              // which set of tiles is open

    ParameterId fDrag = kParamCount;                 // the control being dragged
    float fDragFrom = 0;
    int fDragValue = 0, fPending = 0;
    bool fDragged = false;
    ParameterId fTyping = kParamCount;               // the number box being typed in
    std::string fTyped;

    double fHead = 0, fAimed = 0;                    // the playhead, and where it was last headed
    uint32_t fJumps = 0;
    double fFrom = 0, fTo = 1;                       // what the roll shows, in quarter notes
    std::vector<Shown> fNotes;
    std::vector<int> fRows;

    DISTRHO_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(ArpUI)
};

UI* createUI() { return new ArpUI(); }

END_NAMESPACE_DISTRHO
