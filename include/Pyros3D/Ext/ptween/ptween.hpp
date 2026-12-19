// pTween - a small, header-only tweening library for C++17.
// SPDX-License-Identifier: MIT
//
//     ptween::Engine engine;
//     float x = 0.0f;
//     engine.tween(x).to(10.0f).duration(2.0f).ease(ptween::ease::outCubic).start();
//     // every frame:
//     engine.update(deltaSeconds);
//
// The engine owns every tween. start() returns a Handle that stays safe to
// use after the tween has finished, been stopped, or the engine is gone.
// Not thread-safe: use one engine per thread.

#ifndef PTWEEN_PTWEEN_HPP
#define PTWEEN_PTWEEN_HPP

#include "ease.hpp"
#include "path.hpp"

#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstdint>
#include <functional>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <type_traits>
#include <utility>
#include <vector>

#define PTWEEN_VERSION_MAJOR 2
#define PTWEEN_VERSION_MINOR 2
#define PTWEEN_VERSION_PATCH 0

namespace ptween {

// An easing function: normalized time in [0, 1] -> progress (0 at 0, 1 at 1).
using Ease = std::function<float(float)>;
using Callback = std::function<void()>;

// Pass to repeat() to repeat forever.
inline constexpr int infinite = -1;

class Engine;
class Handle;
class GroupBuilder;
template <class T> class TweenBuilder;

// How values of type T are blended: a + (b - a) * e by default, rounded for
// integers. Specialize it for types that need something else, such as
// rotations, which should slerp:
//
//     template <> struct ptween::Interpolate<Quat> {
//         static Quat lerp(const Quat& a, const Quat& b, float e) { return slerp(a, b, e); }
//     };
//
// e is the eased progress. It can leave [0, 1] with back and elastic easings.
// Paths (along()) are not affected: they need + - and * float.
template <class T, class = void> struct Interpolate {
    static T lerp(const T& a, const T& b, float e) {
        if constexpr (std::is_integral_v<T>) {
            return static_cast<T>(std::llround(static_cast<double>(a) +
                                               (static_cast<double>(b) - static_cast<double>(a)) * e));
        } else {
            return static_cast<T>(a + (b - a) * e);
        }
    }
};

// Put one in any object whose members you tween, and bind the tweens to it
// with owner(). When the object is destroyed, those tweens stop: they never
// write to its memory or call its callbacks again.
//
//     struct Button {
//         float scale = 1.0f;
//         ptween::Lifetime lifetime;
//     };
//     engine.tween(button.scale).to(1.1f).owner(button.lifetime).start();
//
// Copies and moves get a fresh Lifetime, so tweens stay bound to the object
// they were started on.
//
// Objects already held by std::shared_ptr need no Lifetime: pass the
// shared_ptr (or a weak_ptr) to owner() instead.
class Lifetime {
public:
    Lifetime() : token_(std::make_shared<char>()) {}
    Lifetime(const Lifetime&) : Lifetime() {}
    Lifetime(Lifetime&&) noexcept : Lifetime() {}
    Lifetime& operator=(const Lifetime&) { return *this; }
    Lifetime& operator=(Lifetime&&) noexcept { return *this; }
    ~Lifetime() = default;

    // Stops every tween bound so far, as if the owner had been destroyed.
    void reset() { token_ = std::make_shared<char>(); }

private:
    template <class> friend class TweenBuilder;
    friend class GroupBuilder;
    std::shared_ptr<const void> token_;
};

namespace detail {

// Lifetimes (or shared objects) a tween is bound to. It stops when any of
// them is destroyed. An empty weak_ptr counts as destroyed.
using Owners = std::vector<std::weak_ptr<const void>>;

inline bool anyGone(const Owners& owners) {
    for (const auto& o : owners)
        if (o.expired()) return true;
    return false;
}

struct Step {
    float duration = 1.0f;
    float delay = 0.0f;
    int repeat = 0;
    bool yoyo = false;
    Ease ease = ease::linear;
    const void* target = nullptr; // tweened variable, or null for setters
    bool overwrite = false;
    Owners owners;
    std::function<void()> begin;      // captures the start value (once)
    std::function<void(float)> apply; // writes the value for an eased progress
    Callback onStart;
    Callback onUpdate;
    Callback onComplete;

    bool ownerGone() const { return anyGone(owners); }
};

struct Chain {
    std::vector<Step> steps;
    std::uint64_t group = 0;
    std::size_t current = 0;
    float delayLeft = 0.0f;
    float elapsed = 0.0f;
    std::int64_t iteration = 0;
    float timeScale = 1.0f;
    bool entered = false;
    bool paused = false;
    bool alive = true;
    bool finishing = false; // finish(): run to the end now
    bool silent = false;    // seek(): no callbacks

    bool ownerGone() const {
        for (const Step& s : steps)
            if (s.ownerGone()) return true;
        return false;
    }
    bool touches(const void* target) const {
        for (const Step& s : steps)
            if (s.target == target) return true;
        return false;
    }
};

struct Group {
    std::vector<std::uint64_t> members;
    std::size_t left = 0;
    Callback onComplete;
    Owners owners;
    bool quiet = false; // stopped, cleared or seeked past the end: no onComplete
};

inline float sanitizeTime(float t) { return (t > 0.0f && std::isfinite(t)) ? t : 0.0f; }

template <class T> T lerp(const T& a, const T& b, float e) { return Interpolate<T>::lerp(a, b, e); }

// Path sampling for along() + track(). Specialized so that types which
// cannot form a Path (ints, colours) never name Path<T> at all: MSVC would
// otherwise instantiate it from a discarded if-constexpr branch.
// Returns the point and heading (radians) at eased progress e, or nothing
// when there is no path.
template <class T, bool = canPath<T>> struct PathMotion {
    static std::optional<std::pair<T, float>> sample(const std::shared_ptr<const void>&,
                                                      const std::optional<T>&, float) {
        return std::nullopt;
    }
};
template <class T> struct PathMotion<T, true> {
    static std::optional<std::pair<T, float>> sample(const std::shared_ptr<const void>& erased,
                                                      const std::optional<T>& end, float e) {
        if (!erased) return std::nullopt;
        const auto& path = *static_cast<const Path<T>*>(erased.get());
        const Path<T> current = end ? path.withEnd(*end) : path;
        float heading = 0.0f;
        if constexpr (HasXY<T>::value) {
            const T d = current.tangent(e < 0.0f ? 0.0f : (e > 1.0f ? 1.0f : e));
            heading = std::atan2(static_cast<float>(d.y), static_cast<float>(d.x));
        }
        return std::make_pair(current.sample(e), heading);
    }
};

// All tween state for one Engine. Handles and builders reach it through a
// weak_ptr, so they never outlive it unsafely.
//
// Removal rule: chains are only ever marked dead with kill(), and erased by
// purge() when the outermost Guard ends. So pointers into chains_ stay valid
// for the whole of any public call, whatever user callbacks do meanwhile.
class Registry {
public:
    Registry() = default;
    Registry(const Registry&) = delete;
    Registry& operator=(const Registry&) = delete;

    std::uint64_t add(std::vector<Step> steps) {
        assert(!steps.empty());
        Guard guard(*this);
        overwriteTargetsOf(steps);
        return insert(std::move(steps), 0);
    }

    std::uint64_t addGroup(std::vector<std::vector<Step>> members, float stagger, Callback onComplete,
                           Owners owners) {
        Guard guard(*this);
        for (const auto& m : members) overwriteTargetsOf(m);
        if (members.empty()) {
            if (onComplete && !anyGone(owners)) onComplete();
            return 0;
        }
        const std::uint64_t id = nextId_++;
        Group& group = groups_[id];
        group.left = members.size();
        group.onComplete = std::move(onComplete);
        group.owners = std::move(owners);
        for (std::size_t i = 0; i < members.size(); ++i) {
            members[i].front().delay += stagger * static_cast<float>(i);
            group.members.push_back(insert(std::move(members[i]), id));
        }
        return id;
    }

    void update(float dt) {
        if (updating_) return; // update() called from a callback: ignored
        dt = sanitizeTime(dt) * timeScale_;
        Guard guard(*this);
        Updating updating(updating_);
        std::vector<std::uint64_t> ids;
        ids.reserve(chains_.size());
        for (const auto& kv : chains_) ids.push_back(kv.first);
        for (std::uint64_t id : ids) {
            Chain* c = find(id);
            if (c && !c->paused) advance(*c, sanitizeTime(dt * c->timeScale));
        }
    }

    // --- Operations on a handle id: one chain, or every member of a group ---

    void stop(std::uint64_t id) {
        Guard guard(*this);
        auto g = groups_.find(id);
        if (g != groups_.end()) g->second.quiet = true;
        for (Chain* c : resolve(id)) kill(*c, true);
    }

    // Runs to the end right now, firing the remaining callbacks. Infinite
    // repeats end after the current play.
    void finish(std::uint64_t id) {
        Guard guard(*this);
        for (Chain* c : resolve(id)) {
            if (!c->alive || c->finishing) continue;
            c->finishing = true;
            advance(*c, std::numeric_limits<float>::infinity());
        }
    }

    // Moves to `time` (in its own seconds, delays included) without firing
    // callbacks. Seeking past the end finishes silently.
    void seek(std::uint64_t id, float time) {
        if (!std::isfinite(time)) return;
        Guard guard(*this);
        for (Chain* c : resolve(id)) {
            if (!c->alive || c->finishing || c->silent) continue;
            c->current = 0;
            c->entered = false;
            c->elapsed = 0.0f;
            c->iteration = 0;
            c->delayLeft = c->steps.front().delay;
            c->silent = true;
            advance(*c, sanitizeTime(time));
            c->silent = false;
        }
    }

    void setPaused(std::uint64_t id, bool paused) {
        Guard guard(*this);
        for (Chain* c : resolve(id)) c->paused = paused;
    }

    void setTimeScale(std::uint64_t id, float scale) {
        Guard guard(*this);
        for (Chain* c : resolve(id)) c->timeScale = sanitizeTime(scale);
    }

    bool active(std::uint64_t id) const { return first(id) != nullptr; }
    bool paused(std::uint64_t id) const {
        const Chain* c = first(id);
        return c && c->paused;
    }
    float timeScale(std::uint64_t id) const {
        const Chain* c = first(id);
        return c ? c->timeScale : 1.0f;
    }

    // --- Engine-wide operations ---------------------------------------------

    // Stops every tween whose chain touches the given variable. A group it
    // belongs to carries on with its other members.
    void stopTarget(const void* target) {
        Guard guard(*this);
        // Snapshot first: a group's onComplete may start new tweens meanwhile.
        std::vector<Chain*> hits;
        for (auto& kv : chains_)
            if (live(kv.second) && kv.second.touches(target)) hits.push_back(&kv.second);
        for (Chain* c : hits) kill(*c, false);
    }

    bool hasTarget(const void* target) const {
        for (const auto& kv : chains_)
            if (live(kv.second) && kv.second.touches(target)) return true;
        return false;
    }

    void setPausedAll(bool paused) {
        for (auto& kv : chains_) kv.second.paused = paused;
    }

    void clear() {
        Guard guard(*this);
        for (auto& kv : groups_) kv.second.quiet = true;
        for (auto& kv : chains_) kill(kv.second, true);
    }

    std::size_t size() const {
        std::size_t n = 0;
        for (const auto& kv : chains_) n += live(kv.second) ? 1 : 0;
        return n;
    }

    void setTimeScale(float scale) { timeScale_ = sanitizeTime(scale); }
    float timeScale() const { return timeScale_; }

private:
    // Defers erasing dead chains until the outermost public call ends.
    struct Guard {
        explicit Guard(Registry& r) : r_(r), outer_(!r.inCall_) { r_.inCall_ = true; }
        ~Guard() {
            if (!outer_) return;
            r_.purge();
            r_.inCall_ = false;
        }
        Guard(const Guard&) = delete;
        Guard& operator=(const Guard&) = delete;
        Registry& r_;
        bool outer_;
    };

    // Marks that chains are being advanced, so update() can tell it is being
    // called from a callback. Restores the previous value, so it nests.
    struct Updating {
        explicit Updating(bool& flag) : flag_(flag), previous_(flag) { flag_ = true; }
        ~Updating() { flag_ = previous_; }
        Updating(const Updating&) = delete;
        Updating& operator=(const Updating&) = delete;
        bool& flag_;
        bool previous_;
    };

    static bool live(const Chain& c) { return c.alive && !c.ownerGone(); }

    std::uint64_t insert(std::vector<Step> steps, std::uint64_t group) {
        Chain chain;
        chain.group = group;
        chain.delayLeft = steps.front().delay;
        chain.steps = std::move(steps);
        const std::uint64_t id = nextId_++;
        chains_.emplace(id, std::move(chain));
        return id;
    }

    void overwriteTargetsOf(const std::vector<Step>& steps) {
        for (const Step& s : steps)
            if (s.overwrite && s.target) stopTarget(s.target);
    }

    // A running chain, or null. Stops chains whose owner has gone.
    Chain* find(std::uint64_t id) {
        auto it = chains_.find(id);
        if (it == chains_.end() || !it->second.alive) return nullptr;
        if (it->second.ownerGone()) {
            kill(it->second, true);
            return nullptr;
        }
        return &it->second;
    }

    const Chain* first(std::uint64_t id) const {
        auto c = chains_.find(id);
        if (c != chains_.end()) return live(c->second) ? &c->second : nullptr;
        auto g = groups_.find(id);
        if (g == groups_.end()) return nullptr;
        for (std::uint64_t m : g->second.members) {
            auto it = chains_.find(m);
            if (it != chains_.end() && live(it->second)) return &it->second;
        }
        return nullptr;
    }

    // The running chains behind a handle id. Call under a Guard.
    std::vector<Chain*> resolve(std::uint64_t id) {
        std::vector<Chain*> out;
        if (Chain* c = find(id)) {
            out.push_back(c);
            return out;
        }
        auto g = groups_.find(id);
        if (g == groups_.end()) return out;
        const std::vector<std::uint64_t> members = g->second.members;
        for (std::uint64_t m : members)
            if (Chain* c = find(m)) out.push_back(c);
        return out;
    }

    // The only way a chain ends. Fires its group's onComplete when it was the
    // last member, unless the group (or this ending) is quiet.
    void kill(Chain& c, bool quiet) {
        if (!c.alive) return;
        c.alive = false;
        if (c.group == 0) return;
        auto it = groups_.find(c.group);
        if (it == groups_.end()) return;
        Group& g = it->second;
        if (quiet) g.quiet = true;
        if (--g.left != 0) return;
        Callback done;
        if (!g.quiet && !anyGone(g.owners)) done = std::move(g.onComplete);
        groups_.erase(it);
        if (done) done();
    }

    void purge() {
        for (auto it = chains_.begin(); it != chains_.end();)
            it = it->second.alive ? std::next(it) : chains_.erase(it);
    }

    static void applyAt(const Step& s, const Chain& c, float t) {
        if (s.yoyo && (c.iteration % 2) != 0) t = 1.0f - t;
        const float e = t <= 0.0f ? 0.0f : (t >= 1.0f ? 1.0f : s.ease(t));
        s.apply(e);
    }

    // Never calls into a stopped chain, or one whose owner has gone (a value
    // setter or onTargetLost may have destroyed it a moment ago).
    static void fire(const Chain& c, const Callback& fn) {
        if (fn && !c.silent && c.alive && !c.ownerGone()) fn();
    }

    // Checked after every callback: the chain may have been stopped, paused,
    // or its owner destroyed by the callback.
    bool interrupted(Chain& c) {
        if (c.alive && c.ownerGone()) kill(c, true);
        return !c.alive || (c.paused && !c.finishing && !c.silent);
    }

    // Advances one chain, carrying leftover time across plays and steps so a
    // long frame lands exactly where it should.
    void advance(Chain& c, float remaining) {
        Updating updating(updating_);
        for (;;) {
            if (interrupted(c)) return;
            const Step& s = c.steps[c.current];

            if (!c.entered) {
                if (c.delayLeft > 0.0f) {
                    if (remaining < c.delayLeft) {
                        c.delayLeft -= remaining;
                        return;
                    }
                    remaining -= c.delayLeft;
                    c.delayLeft = 0.0f;
                }
                c.entered = true;
                c.elapsed = 0.0f;
                c.iteration = 0;
                s.begin();
                applyAt(s, c, 0.0f);
                fire(c, s.onStart);
                if (interrupted(c)) return;
            }

            const float left = s.duration - c.elapsed;
            if (remaining < left) {
                c.elapsed += remaining;
                applyAt(s, c, c.elapsed / s.duration);
                fire(c, s.onUpdate);
                return;
            }

            remaining -= left;
            c.elapsed = s.duration;
            if (c.finishing && s.repeat != infinite) c.iteration = s.repeat; // land on the final play
            applyAt(s, c, 1.0f);
            fire(c, s.onUpdate);
            if (interrupted(c)) return;

            const bool forever = s.repeat == infinite && s.duration > 0.0f;
            if (!c.finishing && (forever || c.iteration < s.repeat)) {
                ++c.iteration;
                c.elapsed = 0.0f;
                // Skip whole plays in one go, so a huge dt (an app that was
                // suspended, say) cannot spin here for millions of loops.
                if (s.duration > 0.0f && remaining >= s.duration) {
                    const double d = s.duration;
                    const double plays = std::floor(static_cast<double>(remaining) / d);
                    if (forever) {
                        // Only the parity matters for yoyo.
                        c.iteration += std::fmod(plays, 2.0) != 0.0 ? 1 : 0;
                        remaining = static_cast<float>(std::fmod(static_cast<double>(remaining), d));
                    } else {
                        const double skip = std::min(plays, static_cast<double>(s.repeat - c.iteration));
                        c.iteration += static_cast<std::int64_t>(skip);
                        remaining = static_cast<float>(
                            std::max(0.0, static_cast<double>(remaining) - skip * d));
                    }
                }
                continue;
            }

            fire(c, s.onComplete);
            if (!c.alive) return;
            if (c.current + 1 >= c.steps.size()) {
                kill(c, c.silent);
                return;
            }
            ++c.current;
            c.entered = false;
            c.delayLeft = c.steps[c.current].delay;
        }
    }

    std::map<std::uint64_t, Chain> chains_;
    std::map<std::uint64_t, Group> groups_;
    std::uint64_t nextId_ = 1;
    float timeScale_ = 1.0f;
    bool inCall_ = false;
    bool updating_ = false;
};

} // namespace detail

// Refers to a started tween, chain or group. Cheap to copy. Every method is a
// safe no-op once it has ended or its engine has been destroyed.
class Handle {
public:
    Handle() = default;

    void pause() {
        if (auto r = registry_.lock()) r->setPaused(id_, true);
    }
    void resume() {
        if (auto r = registry_.lock()) r->setPaused(id_, false);
    }
    // Stops where it is. No further callbacks fire, a group's onComplete included.
    void stop() {
        if (auto r = registry_.lock()) r->stop(id_);
    }
    // Jumps to the end now, firing the remaining callbacks. A tween that
    // repeats forever ends after its current play.
    void finish() {
        if (auto r = registry_.lock()) r->finish(id_);
    }
    // Moves to `seconds` from the start (delays included) without firing
    // callbacks. Seeking past the end finishes silently.
    void seek(float seconds) {
        if (auto r = registry_.lock()) r->seek(id_, seconds);
    }
    // Speed: 1 is normal, 0.5 half speed, 2 double speed.
    void setTimeScale(float scale) {
        if (auto r = registry_.lock()) r->setTimeScale(id_, scale);
    }
    float timeScale() const {
        auto r = registry_.lock();
        return r ? r->timeScale(id_) : 1.0f;
    }
    bool isActive() const {
        auto r = registry_.lock();
        return r && r->active(id_);
    }
    bool isPaused() const {
        auto r = registry_.lock();
        return r && r->paused(id_);
    }
    explicit operator bool() const { return isActive(); }

private:
    template <class> friend class TweenBuilder;
    friend class GroupBuilder;

    Handle(std::weak_ptr<detail::Registry> registry, std::uint64_t id)
        : registry_(std::move(registry)), id_(id) {}

    std::weak_ptr<detail::Registry> registry_;
    std::uint64_t id_ = 0;
};

// Describes one tween, plus any tweens before it in a chain. Nothing runs
// until start(); a builder can be started more than once.
template <class T> class TweenBuilder {
public:
    using Setter = std::function<void(const T&)>;
    using Getter = std::function<T()>;
    struct MotionResult {
        T value;
        float heading; // radians, for orient()
        bool lostNow;  // the tracked target was found gone on this update
    };
    using Motion = std::function<MotionResult(const T& start, float eased)>;

    // Start value. Defaults to the target's value when the tween begins.
    TweenBuilder& from(const T& value) {
        from_ = value;
        return *this;
    }
    // End value. Defaults to the start value (the tween then only waits).
    TweenBuilder& to(const T& value) {
        to_ = value;
        by_.reset();
        return *this;
    }
    // End at the start value plus `delta`, instead of to(). The start value is
    // read when the tween starts, so "move up by 2" works after any delay.
    TweenBuilder& by(const T& delta) {
        static_assert(std::is_arithmetic_v<T> || detail::HasArithmetic<T>::value, "by() needs T + T");
        by_ = delta;
        to_.reset();
        return *this;
    }
    // In seconds (or whatever unit you pass to update()). Default 1.
    TweenBuilder& duration(float seconds) {
        step_.duration = seconds > 0.0f ? seconds : 0.0f;
        return *this;
    }
    // Wait before this tween begins.
    TweenBuilder& delay(float seconds) {
        step_.delay = seconds > 0.0f ? seconds : 0.0f;
        return *this;
    }
    TweenBuilder& ease(Ease fn) {
        step_.ease = fn ? std::move(fn) : Ease(ease::linear);
        return *this;
    }
    // Extra plays after the first. Pass ptween::infinite to loop forever.
    TweenBuilder& repeat(int times) {
        step_.repeat = times < 0 ? infinite : times;
        return *this;
    }
    // Play every other repeat backwards. Use with repeat(1) or more.
    TweenBuilder& yoyo(bool enabled = true) {
        step_.yoyo = enabled;
        return *this;
    }
    // Stop every other tween of this variable when this one starts. Ideal for
    // UI states such as hover in/out. No effect on setter tweens.
    TweenBuilder& overwrite(bool enabled = true) {
        step_.overwrite = enabled;
        return *this;
    }
    // Stop this tween (and its whole chain) when `lifetime` is destroyed.
    // Call it more than once to bind several: the tween stops when any of
    // them goes, e.g. a missile's own lifetime and its launcher's.
    TweenBuilder& owner(const Lifetime& lifetime) {
        step_.owners.push_back(lifetime.token_);
        return *this;
    }
    // As above, for objects held by std::shared_ptr: the tween stops when the
    // object is destroyed. Holds only a weak_ptr, so it never keeps it alive.
    // A null pointer or an expired weak_ptr stops the tween at once.
    template <class U> TweenBuilder& owner(const std::shared_ptr<U>& object) {
        step_.owners.emplace_back(std::shared_ptr<const void>(object));
        return *this;
    }
    template <class U> TweenBuilder& owner(const std::weak_ptr<U>& object) {
        step_.owners.emplace_back(std::weak_ptr<const void>(object));
        return *this;
    }
    // Move along a curved path instead of from() -> to(). The path is copied,
    // so changing it later does not affect this tween. Easing still applies:
    // it controls how fast the target travels along the path.
    TweenBuilder& along(const Path<T>& path) {
        if (path.empty()) return *this;
        path_ = std::make_shared<const Path<T>>(path);
        makeMotion();
        return *this;
    }
    // Home in on a value that keeps moving, such as an enemy's position. The
    // tween still ends exactly on it, at the end of the duration.
    //   With along(): the path's end point (and its last control point, so the
    //   approach angle is kept) follows `target` every update.
    //   Without: a straight line from the start value to `target`.
    // `target` is read every update, so it must outlive the tween. Pass its
    // Lifetime too (below) for targets that can be destroyed mid-flight.
    TweenBuilder& track(const T& target) {
        tracked_ = &target;
        trackLife_.reset();
        trackGuarded_ = false;
        makeMotion();
        return *this;
    }
    // As track(), for a target that may be destroyed first. When `lifetime`
    // goes, the tween stops reading the target, carries on to its last known
    // position, and calls onTargetLost() once (if set).
    TweenBuilder& track(const T& target, const Lifetime& lifetime) {
        return trackGuardedBy(target, lifetime.token_);
    }
    // As track(), for a target inside an object held by std::shared_ptr.
    template <class U> TweenBuilder& track(const T& target, const std::shared_ptr<U>& object) {
        return trackGuardedBy(target, std::shared_ptr<const void>(object));
    }
    template <class U> TweenBuilder& track(const T& target, const std::weak_ptr<U>& object) {
        return trackGuardedBy(target, std::weak_ptr<const void>(object));
    }
    // Called once when a tracked target's Lifetime is destroyed. Stop the
    // tween here to make the missile explode, or leave it to fly on.
    TweenBuilder& onTargetLost(Callback fn) {
        onTargetLost_ = std::move(fn);
        return *this;
    }
    // With along() or track(): write the direction of travel to `radians` every update,
    // so a sprite can face where it is going. Measured like std::atan2(y, x).
    TweenBuilder& orient(float& radians) {
        static_assert(detail::HasXY<T>::value, "orient() needs a vector type with x and y members");
        angle_ = &radians;
        degrees_ = false;
        return *this;
    }
    // Like orient(), in degrees (as raylib and SFML use).
    TweenBuilder& orientDegrees(float& degrees) {
        static_assert(detail::HasXY<T>::value, "orientDegrees() needs a vector type with x and y members");
        angle_ = &degrees;
        degrees_ = true;
        return *this;
    }
    TweenBuilder& onStart(Callback fn) {
        step_.onStart = std::move(fn);
        return *this;
    }
    TweenBuilder& onUpdate(Callback fn) {
        step_.onUpdate = std::move(fn);
        return *this;
    }
    TweenBuilder& onComplete(Callback fn) {
        step_.onComplete = std::move(fn);
        return *this;
    }

    // Adds another tween that starts when this one completes. Its start value
    // is read when it begins, so it continues from wherever the target is.
    template <class U> TweenBuilder<U> then(U& target) const {
        return TweenBuilder<U>(registry_, withThis(), &target, {});
    }
    template <class U> TweenBuilder<U> then(std::function<void(const U&)> setter) const {
        return TweenBuilder<U>(registry_, withThis(), nullptr, std::move(setter));
    }
    template <class U>
    TweenBuilder<U> then(std::function<U()> getter, std::function<void(const U&)> setter) const {
        return TweenBuilder<U>(registry_, withThis(), nullptr, std::move(setter), std::move(getter));
    }

    // Schedules the whole chain. It begins on the next Engine::update().
    Handle start() const {
        auto registry = registry_.lock();
        if (!registry) return Handle();
        return Handle(registry_, registry->add(withThis()));
    }

private:
    TweenBuilder& trackGuardedBy(const T& target, std::weak_ptr<const void> life) {
        tracked_ = &target;
        trackLife_ = std::move(life);
        trackGuarded_ = true;
        makeMotion();
        return *this;
    }
    friend class Engine;
    friend class GroupBuilder;
    template <class> friend class TweenBuilder;

    TweenBuilder(std::weak_ptr<detail::Registry> registry, std::vector<detail::Step> before,
                 T* target, Setter setter, Getter getter = {})
        : registry_(std::move(registry)), before_(std::move(before)), target_(target),
          setter_(std::move(setter)), getter_(std::move(getter)) {}

    struct Values {
        T* target;
        Setter setter;
        Getter getter;
        std::optional<T> from;
        std::optional<T> to;
        std::optional<T> by;
        std::optional<T> a;
        std::optional<T> b;
        Motion motion; // along() / track(): (start, eased progress) -> point and heading
        float* angle;
        bool degrees;
        Callback onTargetLost;
    };

    std::vector<detail::Step> withThis() const {
        std::vector<detail::Step> steps = before_;
        detail::Step s = step_;
        s.target = target_;
        auto v = std::make_shared<Values>(
            Values{target_, setter_, getter_, from_, to_, by_, {}, {}, motionFactory_ ? motionFactory_() : Motion(),
                   angle_, degrees_, onTargetLost_});
        s.begin = [v] {
            if (v->a) return; // already captured (seek() replays steps)
            if (v->from) {
                v->a = v->from;
            } else if (v->target) {
                v->a = *v->target;
            } else if (v->getter) {
                v->a = v->getter();
            } else if constexpr (std::is_default_constructible_v<T>) {
                v->a = T{}; // setter tween without from(): start from T{}
            } else {
                assert(false && "ptween: a setter tween of this type needs from()");
            }
            if (v->to) {
                v->b = v->to;
            } else if (v->by) {
                if constexpr (detail::HasArithmetic<T>::value || std::is_arithmetic_v<T>) {
                    v->b = static_cast<T>(*v->a + *v->by);
                } else {
                    v->b = v->a;
                }
            } else {
                v->b = v->a;
            }
        };
        s.apply = [v](float e) {
            if (!v->a) return;
            if (v->motion) {
                const MotionResult m = v->motion(*v->a, e);
                if (v->target) *v->target = m.value;
                if (v->setter) v->setter(m.value);
                if (v->angle) *v->angle = v->degrees ? m.heading * (180.0f / ease::detail::pi) : m.heading;
                // Last, after every write: the callback may destroy the owner.
                if (m.lostNow && v->onTargetLost) v->onTargetLost();
                return;
            }
            const T value = detail::lerp(*v->a, *v->b, e);
            if (v->target) *v->target = value;
            if (v->setter) v->setter(value);
        };
        steps.push_back(std::move(s));
        return steps;
    }

    std::weak_ptr<detail::Registry> registry_;
    std::vector<detail::Step> before_;
    T* target_ = nullptr;
    Setter setter_;
    Getter getter_;
    std::optional<T> from_;
    std::optional<T> to_;
    std::optional<T> by_;
    float* angle_ = nullptr;
    bool degrees_ = false;
    detail::Step step_;

    // Motion along a path and/or towards a tracked target. Kept behind
    // std::function so tweens of types that cannot form a Path (colours,
    // say) never instantiate one. A factory, because each start() needs its
    // own last-known-target state.
    std::shared_ptr<const void> path_; // a Path<T>, type-erased (see detail::PathMotion)
    const T* tracked_ = nullptr;
    std::weak_ptr<const void> trackLife_;
    bool trackGuarded_ = false; // track() was given the target's Lifetime
    Callback onTargetLost_;
    std::function<Motion()> motionFactory_;

    void makeMotion() {
        auto path = path_;
        const T* tracked = tracked_;
        const bool guarded = trackGuarded_;
        auto life = trackLife_;
        motionFactory_ = [path, tracked, guarded, life]() -> Motion {
            struct Live {
                std::optional<T> last;
                bool lostFired = false;
            };
            auto live = std::make_shared<Live>();
            return [path, tracked, guarded, life, live](const T& start, float e) {
                bool lostNow = false;
                if (tracked) {
                    if (!guarded || !life.expired()) {
                        live->last = *tracked;
                    } else if (!live->lostFired) {
                        live->lostFired = true; // target gone: fly on to where it was
                        lostNow = true;
                    }
                }
                if (auto onPath = detail::PathMotion<T>::sample(path, live->last, e))
                    return MotionResult{onPath->first, onPath->second, lostNow};
                float heading = 0.0f;
                // track() alone: a straight line to wherever the target is now.
                // Works for any tweenable type, colours and ints included.
                const T end = live->last ? *live->last : start;
                if constexpr (detail::HasXY<T>::value) {
                    const T d = end - start;
                    heading = std::atan2(static_cast<float>(d.y), static_cast<float>(d.x));
                }
                return MotionResult{detail::lerp(start, end, e), heading, lostNow};
            };
        };
    }
};

// Runs several tweens (or chains) at the same time, controlled by one Handle.
//
//     engine.group()
//         .add(engine.tween(panel.y).to(0.0f))
//         .add(engine.tween(panel.alpha).to(1.0f))
//         .onComplete([] { /* both done */ })
//         .start();
class GroupBuilder {
public:
    // Adds a tween or chain. Its builder is copied, so it can be reused.
    template <class T> GroupBuilder& add(const TweenBuilder<T>& tween) {
        members_.push_back(tween.withThis());
        return *this;
    }
    // Starts each member this much later than the one before, e.g. list items.
    GroupBuilder& stagger(float seconds) {
        stagger_ = seconds > 0.0f ? seconds : 0.0f;
        return *this;
    }
    // Stops every member when `lifetime` is destroyed (onComplete won't fire).
    GroupBuilder& owner(const Lifetime& lifetime) {
        owners_.push_back(lifetime.token_);
        return *this;
    }
    // As above, for objects held by std::shared_ptr (only a weak_ptr is kept).
    template <class U> GroupBuilder& owner(const std::shared_ptr<U>& object) {
        owners_.emplace_back(std::shared_ptr<const void>(object));
        return *this;
    }
    template <class U> GroupBuilder& owner(const std::weak_ptr<U>& object) {
        owners_.emplace_back(std::weak_ptr<const void>(object));
        return *this;
    }
    // Fires once every member has ended. Not if the group is stopped,
    // cleared or seeked past the end. Members stopped on their own (by
    // overwrite or stopTweensOf) count as ended. An empty group fires
    // straight away.
    GroupBuilder& onComplete(Callback fn) {
        onComplete_ = std::move(fn);
        return *this;
    }

    Handle start() const {
        auto registry = registry_.lock();
        if (!registry) return Handle();
        std::vector<std::vector<detail::Step>> members = members_;
        for (auto& chain : members)
            for (auto& step : chain) step.owners.insert(step.owners.end(), owners_.begin(), owners_.end());
        return Handle(registry_, registry->addGroup(std::move(members), stagger_, onComplete_, owners_));
    }

private:
    friend class Engine;

    explicit GroupBuilder(std::weak_ptr<detail::Registry> registry) : registry_(std::move(registry)) {}

    std::weak_ptr<detail::Registry> registry_;
    std::vector<std::vector<detail::Step>> members_;
    float stagger_ = 0.0f;
    Callback onComplete_;
    detail::Owners owners_;
};

// Owns and drives tweens. Call update() once per frame.
class Engine {
public:
    Engine() : registry_(std::make_shared<detail::Registry>()) {}
    Engine(const Engine&) = delete;
    Engine& operator=(const Engine&) = delete;

    // Tween a variable. It must outlive the tween: bind the tween with
    // owner(), or stop it first (see stopTweensOf).
    // T needs T + (T - T) * float, e.g. float, double, int or a vector type.
    template <class T> TweenBuilder<T> tween(T& target) {
        return TweenBuilder<T>(registry_, {}, &target, {});
    }

    // Tween a value you apply yourself, e.g. to a setter or a property.
    template <class T> TweenBuilder<T> tween(std::function<void(const T&)> setter) {
        return TweenBuilder<T>(registry_, {}, nullptr, std::move(setter));
    }

    // Tween a property behind a getter and a setter, such as an engine
    // object's position. Without from(), the getter is read when the tween
    // starts (after its delay, or when the previous step of a chain ends).
    template <class T>
    TweenBuilder<T> tween(std::function<T()> getter, std::function<void(const T&)> setter) {
        return TweenBuilder<T>(registry_, {}, nullptr, std::move(setter), std::move(getter));
    }

    // Run several tweens together under one handle.
    GroupBuilder group() { return GroupBuilder(registry_); }

    // Advance every running tween by dt (seconds since the last update).
    void update(float dt) { registry_->update(dt); }

    // Stop every tween of a variable, and whether any is running.
    template <class T> void stopTweensOf(const T& target) { registry_->stopTarget(&target); }
    template <class T> bool isTweening(const T& target) const { return registry_->hasTarget(&target); }

    // Speed of every tween in this engine: 1 normal, 0.2 slow motion, 0 frozen.
    void setTimeScale(float scale) { registry_->setTimeScale(scale); }
    float timeScale() const { return registry_->timeScale(); }

    void pauseAll() { registry_->setPausedAll(true); }
    void resumeAll() { registry_->setPausedAll(false); }
    // Stops every tween. No further callbacks fire.
    void clear() { registry_->clear(); }
    // Number of running chains (each group member counts as one).
    std::size_t size() const { return registry_->size(); }
    bool empty() const { return size() == 0; }

private:
    std::shared_ptr<detail::Registry> registry_;
};

} // namespace ptween

#endif // PTWEEN_PTWEEN_HPP
