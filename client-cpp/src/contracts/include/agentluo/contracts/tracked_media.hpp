#pragma once
#include <agentluo/contracts/json.hpp>
#include <cstddef>
#include <future>
#include <string>
#include <vector>

namespace agentluo {
class ITrackedMediaSender {
  public:
    virtual ~ITrackedMediaSender() = default;
    virtual std::future<Json> send_image_with_id(std::vector<std::byte> bytes, std::string mime, std::string id) = 0;
    virtual std::future<Json> send_voice_pcm_with_id(std::vector<std::byte> pcm, int sample_rate_hz, std::string id) = 0;
};
} // namespace agentluo
