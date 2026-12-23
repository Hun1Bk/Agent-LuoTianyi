#pragma once
#include <agentluo/contracts/json.hpp>
#include <future>
#include <string>

namespace agentluo {
class IPendingCancellation {
  public:
    virtual ~IPendingCancellation() = default;
    virtual std::future<Json> cancel_unconfirmed(std::string request_id) = 0;
    virtual std::future<Json> find_pending_receipt(std::string request_id, std::string epoch) = 0;
};
}
