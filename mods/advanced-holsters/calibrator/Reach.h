// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <deque>
#include <optional>
#include <vector>

namespace reach {
struct Point { float x{}, y{}, z{}; };
inline Point operator-(Point a, Point b) { return {a.x-b.x,a.y-b.y,a.z-b.z}; }
inline Point operator*(Point a, float b) { return {a.x*b,a.y*b,a.z*b}; }
inline float length(Point p) { return std::sqrt(p.x*p.x+p.y*p.y+p.z*p.z); }
struct Frame { double time; Point point; float bodyYaw; std::optional<float> headYaw; };
// Offsets from the grip position sampled backwards along the curve at 5 cm
// intervals. A short reach has fewer checkpoints than a long one.
constexpr size_t maxSteps = 12;
struct Stroke { Point end; std::vector<Point> offsets; };
struct Example { int hand, slot, route; Point start; Stroke stroke; bool conflictsWithOtherChest{}; };
struct Slot { const char* name; unsigned hands; const char* destination; };
constexpr Slot layout[] = {
    {"left thigh",1,"the outside of your left thigh"},
    {"right thigh",2,"the outside of your right thigh"},
    {"right shoulder",2,"your right shoulder"},
    {"left chest",3,"the left side of your chest"},
    {"right chest",3,"the right side of your chest"},
    {"left belly",3,"the left side of your belly"},
    {"right belly",3,"the right side of your belly"},
    {"lower back",3,"the middle of your lower back"}
};
constexpr const char* sides[] = {"left", "right"};
constexpr int slots = int(std::size(layout));
constexpr int none = -1;
inline bool allowed(int hand,int slot) {
    return hand>=0 && hand<2 && slot>=0 && slot<slots && (layout[slot].hands & (1u<<hand));
}
// Horizontal body frame, shared by both hands for a given tracking sample.
struct Heading {
    float x{}, z{-1};
    bool set(float forwardX, float forwardZ) {
        float size = std::hypot(forwardX, forwardZ);
        if (size < .5f) return false;
        x = forwardX / size;
        z = forwardZ / size;
        return true;
    }
    Point relative(Point hand, Point head) const {
        Point d = hand-head;
        return {-z*d.x+x*d.z, d.y, x*d.x+z*d.z};
    }
};

// Express previously recorded body-space points in a corrected horizontal
// frame. A change to the heading estimate is not controller travel.
struct FrameCorrection {
    float angle,cosine,sine;
    explicit FrameCorrection(float radians):angle(radians),cosine(std::cos(radians)),sine(std::sin(radians)) {}
    Point apply(Point p) const { return {cosine*p.x-sine*p.z,p.y,sine*p.x+cosine*p.z}; }
};
struct Trace {
    std::deque<Frame> history;
    void adjust(const FrameCorrection& change) {
        for (auto& f:history) {
            f.point=change.apply(f.point);
            f.bodyYaw+=change.angle;
        }
    }
    void add(double time, Point p, float bodyYaw=0, std::optional<float> headYaw={}, double window=1.4) {
        if (!history.empty() && (time-history.back().time > .125 || time < history.back().time))
            history.clear();
        history.push_back({time,p,bodyYaw,headYaw});
        while (time-history.front().time > window) history.pop_front();
    }
    std::optional<Stroke> stroke() const {
        if (history.size()<3) return {};
        const Frame& last=history.back();
        Stroke result{last.point,{}};
        Point previous=last.point;
        float traversed=0;
        bool moved=false;
        for (auto it=history.rbegin()+1; it!=history.rend(); ++it) {
            Point segment=it->point-previous;
            float distance=length(segment);
            // Skip sub-centimetre jitter while preserving slow, deliberate reaches.
            if (distance<.010f) continue;
            if (length(it->point-last.point)>=.075f && last.time-it->time>=.045) moved=true;
            while (result.offsets.size()<maxSteps) {
                float next=.05f*float(result.offsets.size()+1);
                if (next>traversed+distance) break;
                float t=(next-traversed)/distance;
                Point offset=previous-last.point, d=segment*t;
                result.offsets.push_back({offset.x+d.x,offset.y+d.y,offset.z+d.z});
            }
            if (result.offsets.size()==maxSteps && moved) break;
            traversed+=distance;
            previous=it->point;
        }
        if (!moved || result.offsets.empty()) return {};
        return result;
    }
};

struct Match { int slot{none}; float distance{1.f}; };
// Two different routes must agree with each other as well as with the hand.
// An outlier for the opposite side must not cast a deciding vote at the sternum.
inline Match supportedZone(const std::vector<Example>& examples,int hand,Point p,float radius=.10f) {
    constexpr float margin=.03f, pairSeparation=.15f;
    std::array<float,slots> scores;
    scores.fill(10.f);
    for (auto first=examples.begin();first!=examples.end();++first) {
        if (first->conflictsWithOtherChest || first->hand!=hand || !allowed(hand,first->slot)) continue;
        float firstDistance=length(p-first->stroke.end);
        if (firstDistance>radius+margin) continue;
        for (auto second=first+1;second!=examples.end();++second) {
            if (second->conflictsWithOtherChest || second->hand!=hand || second->slot!=first->slot || second->route==first->route) continue;
            if (length(first->stroke.end-second->stroke.end)>pairSeparation) continue;
            float pairDistance=std::max(firstDistance,length(p-second->stroke.end));
            scores[first->slot]=std::min(scores[first->slot],pairDistance);
        }
    }
    auto best=std::min_element(scores.begin(),scores.end());
    int slot=int(best-scores.begin());
    float distance=*best;
    if (distance>radius) return {};
    *best=10.f;
    if (*std::min_element(scores.begin(),scores.end())-distance<margin) return {};
    return {slot,distance};
}

// A shoulder is beside and behind the headset. When looking sideways, the
// head and estimated torso can bracket the player's actual shoulder line.
inline Match shoulderPocket(const std::vector<Example>& examples,int hand,const Frame& f) {
    constexpr int shoulder=2;
    if (hand!=1 || f.point.y<-.24f || f.point.y>.065f ||
        f.point.z>.02f || std::hypot(f.point.x,f.point.z)<.145f) return {};
    auto test=[&](Point p) -> Match {
        if (p.x<.045f || (p.x<.14f && p.z>-.055f)) return {};
        auto zone=supportedZone(examples,hand,p,.11f);
        return zone.slot==shoulder ? zone : Match{};
    };
    auto match=test(f.point);
    if (match.slot!=none || !f.headYaw) return match;
    float turn=std::remainder(*f.headYaw-f.bodyYaw,6.2831853f);
    if (std::abs(turn)>1.4f) return {};
    return test(FrameCorrection(std::clamp(turn,-.50f,.50f)).apply(f.point));
}

inline bool approachingShoulder(const Stroke& stroke) {
    for (Point offset:stroke.offsets) {
        if (offset.y>.055f && offset.z<-.035f) return false;
        if (offset.y<-.09f || offset.z>.10f || offset.x>.10f) return true;
    }
    return false;
}

// Check the recorded curve backwards from the hand. A pull to the chest
// must come from in front, with no substantial outward reversal on arrival.
inline bool pulledFromFront(const Stroke& stroke) {
    for (Point offset:stroke.offsets) {
        if (offset.z<-.035f) return false;
        if (offset.z>=.18f && stroke.end.z+offset.z>=.30f && offset.z>=.65f*length(offset))
            return true;
    }
    return false;
}

struct RankedSlots { Match first,second; };
inline Match recognize(const std::vector<Example>& examples, int hand,
                       const std::optional<Stroke>& stroke, RankedSlots* ranked=nullptr) {
    if (ranked) *ranked={};
    if (!stroke) return {};
    std::array<float,slots> score;
    score.fill(10.f);
    for (const auto& e : examples) {
        if (e.hand != hand || !allowed(hand,e.slot) || e.conflictsWithOtherChest) continue;
        float endpoint = length(e.stroke.end-stroke->end);
        size_t common=std::min(e.stroke.offsets.size(),stroke->offsets.size());
        if (!common) continue;
        float pathError=0;
        for (size_t i=0;i<common;++i) {
            // Remote parts of a long path help distinguish arcs but should not
            // dominate a good fit at the slot.
            float scale=std::min(1.f,.25f/(.05f*float(i+1)));
            pathError+=scale*length(e.stroke.offsets[i]-stroke->offsets[i]);
        }
        float cost=endpoint+.6f*pathError/float(common);
        score[e.slot] = std::min(score[e.slot],cost);
    }
    int best = int(std::min_element(score.begin(),score.end())-score.begin());
    float distance = score[best];
    score[best] = 10.f;
    auto runner=std::min_element(score.begin(),score.end());
    float next=*runner;
    if (ranked && distance<10.f) {
        ranked->first={best,distance};
        if (next<10.f) ranked->second={int(runner-score.begin()),next};
    }
    if (distance <= .155f && next-distance >= .025f) return {best,distance};

    // Allow an extended arm to come straight back to either chest holster,
    // even when the saved routes to it started near the belt or crossed the body.
    if (pulledFromFront(*stroke)) {
        auto zone=supportedZone(examples,hand,stroke->end);
        constexpr int leftChest=3, rightChest=4;
        if (zone.slot==leftChest || zone.slot==rightChest) return zone;
    }
    return {none,distance};
}

struct Grip {
    bool armed{}, down{};
    bool update(bool valid, float value) {
        if (!valid) { armed = down = false; return false; }
        if (value <= .35f) { armed = true; down = false; }
        if (value < .55f || down || !armed) return false;
        down = true;
        return true;
    }
};
}

