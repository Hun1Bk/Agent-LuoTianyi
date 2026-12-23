#include <agentluo/contracts/chat.hpp>
#include <type_traits>
static_assert(std::is_same_v<agentluo::ChatMessageUpdatedEvent, agentluo::ChatMessageReceivedEvent>);
