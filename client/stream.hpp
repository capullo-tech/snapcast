/***
    This file is part of snapcast
    Copyright (C) 2014-2024  Johannes Pohl

    This program is free software: you can redistribute it and/or modify
    it under the terms of the GNU General Public License as published by
    the Free Software Foundation, either version 3 of the License, or
    (at your option) any later version.

    This program is distributed in the hope that it will be useful,
    but WITHOUT ANY WARRANTY; without even the implied warranty of
    MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
    GNU General Public License for more details.

    You should have received a copy of the GNU General Public License
    along with this program.  If not, see <http://www.gnu.org/licenses/>.
***/

#pragma once

// local headers
#include "common/message/pcm_chunk.hpp"
#include "common/queue.hpp"
#include "common/resampler.hpp"
#include "common/sample_format.hpp"
#include "common/utils/logging.hpp"
#include "double_buffer.hpp"

// 3rd party headers
#ifdef HAS_SOXR
#include <soxr.h>
#endif

// standard headers
#include <atomic>
#include <cstdint>
#include <memory>



/// Time synchronized audio stream
/**
 * Queue with PCM data.
 * Returns "online" server-time-synchronized PCM data
 */
class Stream
{
public:
    /// c'tor
    Stream(const SampleFormat& in_format, const SampleFormat& out_format);
    /// d'tor
    virtual ~Stream() = default;

    /// Adds PCM data to the queue
    void addChunk(std::unique_ptr<msg::PcmChunk> chunk);
    /// Remove all chunks from the queue
    void clearChunks();

    /// Get PCM data, which will be played out in "outputBufferDacTime" time
    /// frame = (num_channels) * (1 sample in bytes) = (2 channels) * (2 bytes (16 bits) per sample) = 4 bytes (32 bits)
    /// @param[out] outputBuffer the buffer to be filled with PCM data
    /// @param outputBufferDacTime the duration until the PCM chunk will be audible
    /// @param frames the number of requested frames to be copied into outputBuffer
    /// @return true if a chunk was available and successfully copied to outputBuffer
    bool getPlayerChunk(void* outputBuffer, const chronos::usec& outputBufferDacTime, uint32_t frames);

    /// Try to get a player chunk and fill the buffer with silence if it fails
    /// @sa getPlayerChunk
    /// @return true if a chunk was available and successfully copied to outputBuffer, else false and outputBuffer is filled with silence
    bool getPlayerChunkOrSilence(void* outputBuffer, const chronos::usec& outputBufferDacTime, uint32_t frames);

    /// "Server buffer": playout latency, e.g. 1000ms
    void setBufferLen(size_t bufferLenMs);

    /// @return sampleformat
    const SampleFormat& getFormat() const
    {
        return format_;
    }

    /// Wait-free 1 Hz playback synchronization statistics snapshot
    struct SyncStats
    {
        int64_t chunk_age_us{0};    ///< latest chunk age [us]
        int64_t mini_median_us{0};  ///< short-window median drift [us]
        int64_t short_median_us{0}; ///< medium-window median drift [us]
        int64_t median_us{0};       ///< long-window median drift [us]
        int64_t time_diff_us{0};    ///< clock diff to server [us]
        int64_t dac_latency_us{0};  ///< output DAC latency [us]
        uint32_t buffer_size{0};    ///< samples in long-window median buffer
        int32_t frame_delta{0};     ///< frames dropped(+) / inserted(-) in last second
        bool hard_sync{false};      ///< whether a hard sync was triggered
    };

    /// @return if chunk was avabilable within @p timeout
    bool waitForChunk(const std::chrono::milliseconds& timeout) const;

    /// Read latest sync stats via lock-free seqlock if newer than @p last_seq
    /// @return true if a new consistent snapshot was written to @p out (updating @p last_seq)
    bool readStats(SyncStats& out, uint64_t& last_seq) const;

    /// Enable or disable wait-free PCM tapping on the real-time audio callback thread.
    void setPcmTapEnabled(bool enabled);

    /// Drain up to @p maxBytes of tapped pre-volume PCM into @p dst (non-blocking, single consumer).
    /// @return bytes written into @p dst, and populates @p outFormat with the stream output format.
    size_t drainPcmTap(uint8_t* dst, size_t maxBytes, SampleFormat& outFormat);

private:
    struct AtomicSyncStats
    {
        std::atomic<int64_t> chunk_age_us{0};
        std::atomic<int64_t> mini_median_us{0};
        std::atomic<int64_t> short_median_us{0};
        std::atomic<int64_t> median_us{0};
        std::atomic<int64_t> time_diff_us{0};
        std::atomic<int64_t> dac_latency_us{0};
        std::atomic<uint32_t> buffer_size{0};
        std::atomic<int32_t> frame_delta{0};
        std::atomic<bool> hard_sync{false};
    };

    void publishStats(const SyncStats& stats);
    /// Request an audio chunk from the front of the stream.
    /// @param outputBuffer will be filled with the chunk
    /// @param frames the number of requested frames
    /// @return the timepoint when this chunk should be audible
    chronos::time_point_clk getNextPlayerChunk(void* outputBuffer, uint32_t frames);

    /// Request an audio chunk from the front of the stream with a tempo adaption
    /// @param outputBuffer will be filled with the chunk
    /// @param frames the number of requested frames
    /// @param framesCorrection number of frames that should be added or removed.
    ///        The function will allways return "frames" frames, but will fit "frames + framesCorrection" frames into "frames"
    ///        so if frames is 100 and framesCorrection is 2, 102 frames will be read from the stream and 2 frames will be removed.
    ///        This makes us "fast-forward" by 2 frames, or if framesCorrection is -3, 97 frames will be read from the stream and
    ///        filled with 3 frames (simply by dublication), this makes us effectively slower
    /// @return the timepoint when this chunk should be audible
    chronos::time_point_clk getNextPlayerChunk(void* outputBuffer, uint32_t frames, int32_t framesCorrection);

    /// Request a silent audio chunk
    /// @param outputBuffer will be filled with the chunk
    /// @param frames the number of requested frames
    void getSilentPlayerChunk(void* outputBuffer, uint32_t frames) const;

    void updateBuffers(chronos::usec::rep age);
    void resetBuffers();
    void setRealSampleRate(double sampleRate);

    SampleFormat format_;
    SampleFormat in_format_;

    Queue<std::shared_ptr<msg::PcmChunk>> chunks_;
    DoubleBuffer<chronos::usec::rep> miniBuffer_;
    DoubleBuffer<chronos::usec::rep> shortBuffer_;
    DoubleBuffer<chronos::usec::rep> buffer_;
    /// current chunk (oldest, to be played)
    std::shared_ptr<msg::PcmChunk> chunk_;
    /// most recent chunk (newly queued)
    std::shared_ptr<msg::PcmChunk> recent_;
    DoubleBuffer<chronos::msec::rep> latencies_;

    chronos::usec::rep median_;
    chronos::usec::rep shortMedian_;
    time_t lastUpdate_;
    uint32_t playedFrames_;
    int32_t correctAfterXFrames_;
    std::atomic<chronos::msec> bufferMs_;

    std::unique_ptr<Resampler> resampler_;

    std::vector<char> resample_buffer_;
    std::vector<char> read_buffer_;
    int frame_delta_;
    // int64_t next_us_;

    mutable std::mutex mutex_;

    bool hard_sync_;

    /// Log "failed to get chunk" only once per second
    utils::logging::TimeConditional time_cond_;

    /// Wait-free seqlock for 1 Hz sync statistics
    std::atomic<uint64_t> stats_seq_{0};
    AtomicSyncStats stats_atomic_;

    /// Lock-free SPSC ring buffer for wait-free pre-volume PCM tapping
    static constexpr size_t kPcmTapCapacity = 1u << 18; // 256 KiB (~1.36 s @ 48 kHz 16-bit stereo)
    static constexpr size_t kPcmTapMask = kPcmTapCapacity - 1;
    void writePcmTap(const void* data, size_t bytes);
    std::atomic<bool> pcm_tap_enabled_{false};
    std::atomic<uint64_t> pcm_tap_write_{0};
    std::atomic<uint64_t> pcm_tap_read_{0};
    std::unique_ptr<uint8_t[]> pcm_tap_ring_;
    std::mutex pcm_tap_alloc_mutex_;
};
