#pragma once
#include "mailbox.hpp"
#include "stream_history.hpp"
#include <agentluo/contracts/call_audio_frame.hpp>
#include <atomic>

namespace agentluo::call::detail {
class PlaybackStreams {
    IAudioService& audio_;
    static std::uint64_t next_generation() {
        // The clock seed also separates contexts after unloading/reloading the DSO.
        static std::atomic<std::uint64_t> next{static_cast<std::uint64_t>(
            std::chrono::steady_clock::now().time_since_epoch().count())};
        return next.fetch_add(1, std::memory_order_relaxed);
    }
    std::uint64_t generation_{next_generation()};
    StreamHistory interrupted_streams_;
    StreamHistory completed_streams_;
    struct PlaybackStream {
        std::string response_;
        bool final_{}, rendered_{};
    };
    std::map<std::uint32_t, PlaybackStream> streams_;

  public:
    explicit PlaybackStreams(IAudioService& audio) : audio_(audio) {
    }
    std::uint64_t generation() const { return generation_; }
    std::string audio_id(std::uint32_t stream) const {
        return "call:" + std::to_string(generation_) + ":" + std::to_string(stream);
    }
    void reset();
    void interrupt(std::uint32_t stream);
    void barge_in();
    void register_stream(const Json&);
    bool accept(const CallAudioFrame& frame);
    bool abandon(std::uint32_t stream);
    void play(const CallAudioFrame& frame);
    void rendered(std::uint32_t stream);
    std::optional<Json> confirmation(std::uint32_t stream) const;
    void confirmed(std::uint32_t stream);
    std::vector<std::uint32_t> rendered_streams() const;
};
} // namespace agentluo::call::detail
