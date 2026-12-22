// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "Profile.h"
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <random>
#include <sstream>
#include <stdexcept>
#include <string>

namespace reach {
namespace fs = std::filesystem;
constexpr const char* starts[] = {
    "Let your arm hang by your side. Move your hand about 10 cm (4 in) forward.",
    "Bend your elbow and hold your hand out in front of your belt.",
    "Raise your hand to chest height. Leave some space between your hand and your chest."
};
constexpr int routes=int(std::size(starts));
static_assert(routes==profileRoutes);
struct Task { int hand, slot, route; }; // negative slots are ordinary-grip controls
enum class Mode { orient, train, test, result, free, review, repair };
inline std::string label(int slot) { return slot<0 ? "no draw" : layout[slot].name; }
inline void writePoint(std::ostream& out,Point p) { out<<p.x<<' '<<p.y<<' '<<p.z; }
struct Practice {
    Mode mode = Mode::orient;
    std::vector<Example> examples;
    std::vector<Task> tasks;
    size_t index{}, selected{};
    Mode returnMode=Mode::orient;
    std::optional<Frame> mark;
    int correct{}, wrong{}, missed{}, falseDraw{}, ordinary{}, trackingRetries{};
    bool exitRequested{}, retryPending{};
    double acceptAfter{};
    std::string note;
    fs::path directory;
    std::ofstream results, paths;
    std::mt19937 rng{std::random_device{}()};

    explicit Practice(fs::path dir) : directory(std::move(dir)) {
        fs::create_directories(directory);
        std::ifstream in(directory/"profile-v2.txt");
        examples=readProfile(in);
    }
    void saveProfile() {
        checkChestLabels(examples);
        auto temp=directory/("profile-v2-"+std::to_string(rng())+".tmp");
        std::ofstream out(temp, std::ios::trunc);
        out << std::setprecision(8);
        for (const auto& e : examples) {
            out<<e.hand<<' '<<e.slot<<' '<<e.route<<' ';
            writePoint(out,e.start); out<<' '; writePoint(out,e.stroke.end);
            out<<' '<<e.stroke.offsets.size();
            for (Point offset:e.stroke.offsets) { out<<' '; writePoint(out,offset); }
            out<<'\n';
        }
        out.close();
        if (!out) throw std::runtime_error("Could not save the calibration profile.");
        fs::rename(temp,directory/"profile-v2.txt");
    }
    void begin(bool train) {
        tasks.clear(); index=0; mark.reset(); retryPending=false;
        if (train) examples.clear();
        mode=train ? Mode::train : Mode::test;
        correct=wrong=missed=falseDraw=ordinary=trackingRetries=0;
        for (int pass=0;pass<(train?routes:1);++pass) {
            for (int slot=0;slot<slots;++slot) for (int hand=0;hand<2;++hand)
                if (allowed(hand,slot)) tasks.push_back({hand,slot,train?pass:-1});
        }
        if (!train) {
            for (int hand=0;hand<2;++hand) {
                tasks.push_back({hand,-1,-1});
                tasks.push_back({hand,-2,-1});
            }
            std::shuffle(tasks.begin(),tasks.end(),rng);
        }
    }
    bool learning() const { return mode==Mode::train || mode==Mode::repair; }
    Task currentTask() const {
        if (mode==Mode::repair) {
            const auto& e=examples.at(selected);
            return {e.hand,e.slot,e.route};
        }
        return tasks.at(index);
    }
    // Flag a destination only when the other two starts agree on where it is.
    // The paths themselves are supposed to differ.
    float outlierDistance(const Example& candidate) const {
        std::array<Point,2> others{};
        size_t count=0;
        for (const auto& e:examples) {
            if (e.hand==candidate.hand && e.slot==candidate.slot && e.route!=candidate.route && count<2)
                others[count++]=e.stroke.end;
        }
        if (count!=2 || length(others[0]-others[1])>.15f) return 0;
        float nearest=std::min(length(candidate.stroke.end-others[0]),length(candidate.stroke.end-others[1]));
        return nearest>.20f ? nearest : 0;
    }
    void advanceTest() {
        retryPending=false;
        if (++index==tasks.size()) mode=Mode::result;
    }
    bool trigger(int hand,double now) {
        if (mode==Mode::test && retryPending && hand==0) {
            advanceTest();
            note.clear();
            acceptAfter=now+.15;
            return true;
        }
        if (mode==Mode::train && hand==0) {
            if (mark) mark.reset();
            else if (index>0) { --index; examples.pop_back(); }
            note="Repeat this starting position.";
        } else if (mode==Mode::repair) {
            mark.reset(); note.clear(); mode=Mode::review;
        } else if (mode==Mode::review) {
            selected=(selected+(hand==0?examples.size()-1:1))%examples.size();
        } else if (!learning() && hand==1 && !examples.empty()) {
            returnMode=mode; mode=Mode::review; note.clear();
            selected=examples.size()-1;
            float highest=0;
            for (size_t i=0;i<examples.size();++i) {
                if (examples[i].conflictsWithOtherChest) { selected=i; break; }
                float distance=outlierDistance(examples[i]);
                if (distance>highest) { selected=i; highest=distance; }
            }
        } else return false;
        acceptAfter=now+.15;
        return true;
    }
    bool capturing(int hand) const {
        return mark.has_value() && learning() && currentTask().hand==hand;
    }
    void interrupt(int hand) {
        if (mark && (hand<0 || capturing(hand))) {
            mark.reset(); ++trackingRetries;
            note="Tracking paused. Repeat step 1 with the same hand.";
        }
    }
    std::string prompt() const {
        if (mode==Mode::review) {
            const auto& e=examples.at(selected);
            std::string text="Redo saved reach "+std::to_string(selected+1)+" / "+std::to_string(examples.size())+
                "\n"+sides[e.hand]+" hand to "+label(e.slot)+"\n"+starts[e.route];
            float distance=outlierDistance(e);
            if (e.conflictsWithOtherChest) text+="\nEnded on the opposite chest. Redo this reach." ;
            else if (distance) text+="\nEnded "+std::to_string(std::lround(100*distance))+" cm from the other two.";
            return text+"\nIndex triggers browse. Right grip selects. Left grip exits.";
        }
        if (mode == Mode::orient)
            return "Relax your arms and look straight ahead.\nThe grip is on the side of your controller.\n"+
                std::string(examples.empty() ? "Squeeze and release either grip to begin training." :
                "Squeeze the right grip to test your saved reaches.\nSqueeze the left grip to train again.\nRight index trigger to redo one saved reach.");
        if (mode == Mode::result) {
            return "Correct draws    "+std::to_string(correct)+" / "+std::to_string(correct+wrong+missed)+"\nWrong slot    "+
                std::to_string(wrong)+"     Misses    "+std::to_string(missed)+
                "\nAccidental draws    "+std::to_string(falseDraw)+" / "+std::to_string(ordinary)+
                "     Tracking retries    "+std::to_string(trackingRetries)+"\nRight grip for free practice. Left grip to exit.\nRight index trigger to redo a saved reach.";
        }
        if (mode == Mode::free) return "Free practice\nReach until you feel a tap, then squeeze.\nAlready there? Move sideways about 3 cm and squeeze again.\nRight index trigger to redo a saved reach."+
            (note.empty()?std::string{}:"\nLast reach - "+note);
        auto t = currentTask();
        std::string hand=std::string(sides[t.hand])+" hand";
        std::string counter=std::to_string(index+1)+" / "+std::to_string(tasks.size());
        std::string grip=std::string(sides[t.hand])+" grip";
        std::string feedback=note.empty()?"":"\n"+note;
        if (learning()) {
            std::string header=mode==Mode::repair?"Redo "+label(t.slot):"Training "+counter;
            if (feedback.empty()) feedback=mode==Mode::repair?"\nIndex trigger cancels.":
                (mark?"\nLeft index trigger resets this start.":index?"\nLeft index trigger redoes the previous reach.":"");
            if (!mark)
                return header+"    Step 1 of 2\nUse your "+hand+".\n"+starts[t.route]+
                    "\nSqueeze the "+grip+" here to mark your start."+feedback;
            return header+"    Step 2 of 2\nRelease the "+grip+".\nReach with your "+hand+
                " to "+layout[t.slot].destination+".\nSqueeze and release the "+grip+" there."+feedback;
        }
        if (retryPending) return "Retry "+label(t.slot)+" with your "+hand+".\nRelease the grip. Move your hand sideways about 3 cm.\nFeel the tap, then squeeze again.\nLeft index trigger skips. Your first score is saved.";
        std::string action;
        if (t.slot==-1) action="Let your "+hand+" rest by your side.\nKeep it still and squeeze the "+grip+".";
        else if (t.slot==-2) action="Reach straight in front of you with your "+hand+
            ".\nSqueeze the "+grip+" with your hand outstretched.";
        else action="Start with your "+hand+" wherever it feels natural.\nReach to "+layout[t.slot].destination+
            ".\nFeel the tap, then squeeze the "+grip+".";
        return "Blind test "+counter+"\n"+action+"\nRelease the grip for the next reach."+feedback;
    }
    void openLog(const std::string& id) {
        results.open(directory/("attempts-"+id+".tsv"));
        paths.open(directory/("paths-"+id+".tsv"));
        if (!paths || !results) throw std::runtime_error("Could not open calibration logs.");
        results << "phase\ttrial\thand\trequested\toutcome\tdistance_m\tstart_cue\n";
        paths << "phase\ttrial\thand\tseconds_before_grip\tright_m\tup_m\tforward_m\tbody_yaw_rad\thead_yaw_rad\n";
    }
    void record(int hand, const Trace& trace, const std::string& outcome, float distance) {
        const char* phase = mode==Mode::repair?"redo":mode==Mode::train?"training":mode==Mode::test?(retryPending?"retry":"test"):"free";
        int expected = mode==Mode::free?-1:currentTask().slot;
        results << phase << '\t' << (mode==Mode::repair?selected:index)+1 << '\t' << sides[hand] << '\t'
            << (mode==Mode::free ? "free" : label(expected)) << '\t' << outcome << '\t' << distance << '\t';
        if (learning()) results<<starts[currentTask().route];
        results<<std::endl;
        for (auto f : trace.history) {
            paths << phase << '\t' << (mode==Mode::repair?selected:index)+1 << '\t' << sides[hand] << '\t'
                  << f.time-trace.history.back().time << '\t' << f.point.x << '\t' << f.point.y << '\t' << f.point.z << '\t' << f.bodyYaw << '\t';
            if(f.headYaw) paths << *f.headYaw;
            paths << '\n';
        }
        paths.flush();
    }
    // Call once for the rising grip edge; the host clears the traces after a trial.
    void press(int hand, const Trace& trace, double now, bool trackedAtGrip=true, std::optional<Match> liveMatch={}) {
        if (now < acceptAfter) return;
        acceptAfter = (mode==Mode::free || retryPending) ? now : now+.45;
        note.clear();
        if (mode==Mode::review) {
            mode=hand==1?Mode::repair:returnMode;
            return;
        }
        if (mode==Mode::orient) { begin(examples.empty() || hand==0); return; }
        if (mode==Mode::result) {
            if (hand==0) exitRequested=true;
            else {mode=Mode::free; index=0;}
            return;
        }
        if (!trackedAtGrip && mode!=Mode::free && currentTask().hand==hand) {
            mark.reset(); ++trackingRetries;
            record(hand,trace,"tracking unavailable",-1);
            note="Tracking paused. Release the grip and try again.";
            return;
        }
        auto stroke = trace.stroke();
        auto match = liveMatch ? *liveMatch : recognize(examples,hand,stroke);
        if (mode==Mode::free) {
            note = label(match.slot);
            record(hand,trace,label(match.slot),match.distance);
            ++index;
            return;
        }
        auto t = currentTask();
        if (t.hand!=hand) { note="Use your "+std::string(sides[t.hand])+" hand for this reach."; return; }
        if (learning()) {
            if (trace.history.empty()) { note="Tracking paused. Release the grip and try again."; return; }
            if (!mark) {
                Point start=trace.history.back().point;
                for (const auto& e:examples) {
                    if (e.hand==hand && e.slot==t.slot && e.route!=t.route && length(e.start-start)<.10f) {
                        note="Try a start at least 10 cm (4 in) from your earlier one.";
                        return;
                    }
                }
                mark=trace.history.back();
                acceptAfter=now; // Release and arrival may be close together on short reaches.
                return;
            }
            Frame start=*mark;
            mark.reset();
            if (trace.history.front().time!=start.time || now-start.time>8 ||
                !stroke || length(stroke->end-start.point)<.10f) {
                record(hand,trace,"incomplete trajectory",-1);
                if (now-start.time>8) note="That reach timed out. Repeat both steps within 8 seconds.";
                else if (trace.history.front().time!=start.time) note="Tracking paused. Repeat both steps.";
                else note="Start farther from the holster so your hand travels at least 10 cm (4 in).";
                return;
            }
            Example sample{hand,t.slot,t.route,start.point,*stroke};
            if (mode==Mode::repair) {
                // Reload just before replacing the selected entry. Another session
                // may have completed a different repair since this picker opened.
                Practice saved(directory);
                auto target=std::find_if(saved.examples.begin(),saved.examples.end(),[&](const Example& e){
                    return e.hand==hand && e.slot==t.slot && e.route==t.route;
                });
                if (target==saved.examples.end()) {
                    note="Saved profile unavailable. Retry or cancel.";
                    return;
                }
                *target=std::move(sample);
                saved.saveProfile();
                record(hand,trace,"sample replaced",0);
                examples=std::move(saved.examples);
                begin(false);
                note="Reach updated. Start the new test.";
                return;
            }
            if (outlierDistance(sample)) note="Previous endpoint looks unusual. Left index trigger to redo.";
            examples.push_back(std::move(sample));
            record(hand,trace,"sample saved",0);
        } else {
            record(hand,trace,label(match.slot),match.distance);
            if (!retryPending) {
                if (t.slot<0) { ++ordinary; if (match.slot!=none) ++falseDraw; }
                else if (match.slot==t.slot) ++correct;
                else {
                    if (match.slot==none) ++missed;
                    else ++wrong;
                    retryPending=true;
                    acceptAfter=now;
                    return;
                }
            }
            if (retryPending) note="Retry - "+label(match.slot);
            advanceTest();
            return;
        }
        if (++index < tasks.size()) return;
        if (mode==Mode::train) { saveProfile(); begin(false); }
        else mode=Mode::result;
    }
};
}

