// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include "cabbird/sdk/cpp.hpp"
#include "cabbird/sdk/services/ipc.h"
#include <chrono>
#include <cstdint>
#include <cstring>
#include <map>
#include <mutex>
#include <optional>
#include <stdexcept>

namespace cabbird::plugins::dorm_ownership {
inline constexpr auto kEndpoint = "cabbird.appearance-tools.dorm-ownership";
inline constexpr auto kRequestSchema = "cabbird.appearance-tools.dorm-ownership/request/v1;packed-le;u32:item";
inline constexpr auto kResponseSchema = "cabbird.appearance-tools.dorm-ownership/response/v1;packed-le;u32:handled;u32:owned";
struct Request { std::uint32_t item{}; };
struct Response { std::uint32_t handled{}, owned{}; };
static_assert(sizeof(Request) == 4 && sizeof(Response) == 8);
inline CabbirdIpcEndpointSelectorV1 Selector() {
    CabbirdIpcEndpointSelectorV1 s{sizeof(s)};
    s.endpoint_id=sdk::StringView(kEndpoint); s.major_version=1;
    // SHA-256 of the exact UTF-8 schema strings above, without a newline.
    s.request_schema={{0x24,0x0b,0x7a,0x59,0x93,0x19,0x0a,0x5e,0x4b,0xcb,0xeb,0x3f,0x17,0x27,0x26,0xa2,0xe1,0xdc,0x04,0xcf,0x28,0x6b,0x03,0xc0,0xcc,0x34,0x63,0x11,0x48,0x44,0x5e,0x9c}};
    s.response_schema={{0xd9,0x70,0xb8,0x94,0x6f,0x33,0x3e,0x50,0x15,0x38,0x95,0x96,0x83,0xc1,0x55,0x58,0x27,0x4f,0x81,0xd9,0x87,0xfb,0x89,0xd8,0xc0,0x57,0x0a,0x43,0x26,0x44,0xa6,0xca}};
    return s;
}
inline CabbirdIpcEndpointDescriptorV1 Descriptor() {
    const auto s=Selector(); CabbirdIpcEndpointDescriptorV1 d{sizeof(d)};
    d.endpoint_id=s.endpoint_id; d.major_version=s.major_version;
    d.request_schema=s.request_schema; d.response_schema=s.response_schema;
    d.modes=CABBIRD_IPC_MODE_V1_ASYNC_REQUEST; d.affinity=CABBIRD_IPC_AFFINITY_V1_GAME;
    d.timeout_milliseconds=5000; d.reentrancy=CABBIRD_IPC_REENTRANCY_V1_REJECT;
    d.maximum_request_bytes=sizeof(Request); d.maximum_response_bytes=sizeof(Response);
    d.maximum_queue_depth=64; return d;
}
inline bool Missing(CabbirdStatusV1 s) {
    return s.code==CABBIRD_STATUS_V1_NOT_FOUND && s.reserved==CABBIRD_IPC_ERROR_V1_PROVIDER_MISSING;
}

// Game issues/polls one item at a time. Completion only copies native scalars;
// it can run on the timeout worker and never touches managed objects. The owner
// outlives callbacks through its plugin generation barrier.
class AsyncQuery final {
public:
    struct Answer { bool missing{}, owned{}; };
    void Bind(const CabbirdIpcServiceV1* ipc) { ipc_=ipc; }
    bool RequiresCleanup() const { return pending_.id!=0; }
    void Reset() {
        discard_=true;
        { std::scoped_lock lock(mutex_); completed_.clear(); }
        if (pending_.id) {
            const auto s=ipc_->cancel(ipc_->user,pending_);
            if (!sdk::Succeeded(s) && s.code!=CABBIRD_STATUS_V1_CANCELLED && s.code!=CABBIRD_STATUS_V1_NOT_FOUND)
                throw std::runtime_error("Dorm ownership query cancellation is pending");
            pending_={};
        }
        discard_=false;
    }
    std::optional<Answer> Poll(std::uint32_t item) {
        if (discard_) Reset();
        if (pending_.id) {
            if (item!=item_) throw std::runtime_error("Dorm ownership query item changed");
            std::optional<Completion> result;
            {
                std::scoped_lock lock(mutex_);
                const auto found=completed_.find(pending_.id);
                if (found!=completed_.end() && found->second.generation==pending_.generation) result=found->second;
                completed_.clear();
            }
            if (result) {
                pending_={};
                // Missing after dispatch cannot authorize a possibly synthetic
                // getter. Retry resolution from the next Game poll instead.
                if (result->code!=CABBIRD_STATUS_V1_OK || result->size!=sizeof(Response) ||
                    result->response.handled!=1 || result->response.owned>1)
                    throw std::runtime_error("Authentic dorm ownership is unavailable");
                return Answer{false,result->response.owned!=0};
            }
            // Endpoint withdrawal cancels queued requests without completion.
            if (std::chrono::steady_clock::now()-started_>std::chrono::seconds(5)) {
                Reset(); throw std::runtime_error("Dorm ownership query timed out");
            }
            return {};
        }
        if (!ipc_) return Answer{true,false}; // Legacy standalone fixture only.
        if (!ipc_->invoke_async || !ipc_->cancel) throw std::runtime_error("Dorm ownership IPC is unavailable");
        auto s=Selector(); const Request request{item}; item_=item;
        started_=std::chrono::steady_clock::now();
        const auto status=ipc_->invoke_async(ipc_->user,&s,
            {reinterpret_cast<const std::uint8_t*>(&request),sizeof(request)},Complete,this,&pending_);
        if (Missing(status) && !pending_.id) return Answer{true,false};
        if (!sdk::Succeeded(status) || !pending_.id) {
            discard_=pending_.id!=0; throw std::runtime_error("Dorm ownership request is unavailable");
        }
        return {};
    }
private:
    struct Completion { std::uint64_t generation{}; std::uint32_t code{}; std::size_t size{}; Response response{}; };
    static void CABBIRD_CALL Complete(void* raw,CabbirdGenerationHandleV1 handle,
                                     CabbirdStatusV1 status,CabbirdByteSpanV1 bytes) noexcept {
        try {
            auto& q=*static_cast<AsyncQuery*>(raw);
            Completion c{handle.generation,status.code,bytes.size,{}};
            if (bytes.data && bytes.size==sizeof(Response)) std::memcpy(&c.response,bytes.data,sizeof(Response));
            else c.size=0;
            std::scoped_lock lock(q.mutex_); q.completed_[handle.id]=c;
        } catch (...) {}
    }
    const CabbirdIpcServiceV1* ipc_{};
    CabbirdGenerationHandleV1 pending_{};
    std::uint32_t item_{}; bool discard_{};
    std::chrono::steady_clock::time_point started_{};
    std::mutex mutex_; std::map<std::uint64_t,Completion> completed_;
};
} // namespace cabbird::plugins::dorm_ownership
