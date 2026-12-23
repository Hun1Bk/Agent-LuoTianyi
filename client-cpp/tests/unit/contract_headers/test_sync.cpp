#include <agentluo/contracts/sync.hpp>
#include <type_traits>
static_assert(std::is_same_v<agentluo::HistoryEpochChangedEvent, agentluo::CacheResetEvent>);
