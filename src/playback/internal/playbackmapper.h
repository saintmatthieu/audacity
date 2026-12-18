/*
* Audacity: A Digital Audio Editor
*/
#pragma once

#include <cstdint>
#include <optional>

#include "audio/iplaybackmapper.h"

// xenium names a policy `slots`, which Qt defines as a macro
#pragma push_macro("slots")
#undef slots
#include <xenium/seqlock.hpp>

namespace au::playback {
//! Two slots, so that a reader never waits for the writer
template<typename T>
using NonBlockingSeqlock = xenium::seqlock<T, xenium::policy::slots<2> >;
}
#pragma pop_macro("slots")

namespace au::playback {
struct Selection {
    double start = 0.0;
    double end = 0.0;
};

struct Loop {
    double start = 0.0;
    double end = 0.0;
};

// Outside PlaybackMapper, so that its seqlocks can check them
namespace detail {
//! What the main thread sets
struct PlaybackMapperInputs {
    std::optional<Selection> selection;
    std::optional<Loop> loop;
    double playableEnd = 0.0;
    uint64_t changes = 0;
    uint64_t loopChanges = 0;
};

struct PlaybackMapping {
    //! The position of an index outside the loop is the index plus this
    int64_t offset = 0;
    bool looping = false;
    int64_t loopStart = 0;
    int64_t loopEnd = 0;
    //! Where playback stops, if not looping
    int64_t end = 0;
    //! Counts the writes
    uint64_t version = 0;
};

// xenium copies whole words
static_assert(sizeof(PlaybackMapperInputs) % sizeof(std::uintptr_t) == 0);
static_assert(sizeof(PlaybackMapping) % sizeof(std::uintptr_t) == 0);
}

//! The one place that decides where playback goes: the selection being played, the loop, the playable end and seeks
/*!
 * - A selection being played bounds playback, and the loop is then ignored, unless playback was seeked past its end.
 *   Its end moved behind playback ends it; moved past it, it bounds playback again.
 * - An active loop captures playback at or before its end: left of it, playback rolls into it, and it wraps at its end.
 *   A loop end moved left of a looping playback keeps it captured within an allowance, after which it wraps.
 * - Otherwise playback stops at the playable end.
 *
 * Setters are for the main thread, and the engine takes their changes on as its device clock advances. Times are in seconds.
 */
class PlaybackMapper final : public audio::IPlaybackMapper
{
public:
    explicit PlaybackMapper(double sampleRate);

    void setSelection(std::optional<Selection> selection);
    void setLoop(std::optional<Loop> loop);
    void setPlayableEnd(double time);

private:
    // For the engines, through IPlaybackMapper only
    audio::ProjectPeriod deviceToProjectPeriod(audio::DevicePeriod period) const override;
    uint64_t version() const override;
    void setSampleRate(double rate) override;
    void advanceDeviceClock(int64_t samples) override;
    void seek(double time) override;

    using Inputs = detail::PlaybackMapperInputs;
    using Mapping = detail::PlaybackMapping;

    enum class ResyncReason {
        Seek,
        LoopAdjustment,
        NotLoopAdjustment,
    };

    int64_t toSamples(double time) const;
    //! NOTE: Precision depends on advanceDeviceClock increments
    double playheadTime() const;
    int64_t playheadSample() const;
    void post();
    //! Whether the main thread changed something, and what
    std::optional<ResyncReason> takeInputs();
    void resync(int64_t projectRefSample, ResyncReason);
    static audio::ProjectPeriod deviceToProjectPeriod(const audio::DevicePeriod&, const Mapping&);

    // Main thread
    Inputs m_set;
    NonBlockingSeqlock<Inputs> m_posted { Inputs {} };

    // Engine thread
    double m_sampleRate = 0.0;
    Inputs m_inputs;
    bool m_seekedPastTheSelection = false;
    Mapping m_mapping;
    int64_t m_deviceSample = 0;

    // Written by the engine thread, read by any
    xenium::seqlock<Mapping> m_published { Mapping {} };
};
}
