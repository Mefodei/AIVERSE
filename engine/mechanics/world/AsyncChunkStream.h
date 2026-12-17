#pragma once
#include "ChunkStreamer.h"
#include <any>
#include <memory>
#include <utility>
#include <string>

namespace aiverse::world {
// CPU preparation owns no GPU or live collision objects. Publication/retirement run on caller thread.
class AsyncChunkStream {
public:
    // A job transports prepared data only. Keep the concrete shared owner for
    // destruction on cancellation and check its type at the publication boundary.
    struct Payload {
        Payload() = default;
        template<class T> Payload(std::shared_ptr<T> data) {
            if (data) value = std::move(data);
        }
        explicit operator bool() const { return value.has_value(); }
        template<class T> const std::shared_ptr<T>& get() const {
            return std::any_cast<const std::shared_ptr<T>&>(value);
        }
        void reset() { value.reset(); }
    private:
        std::any value;
    };
    using Prepare=std::function<Payload(Cell)>;
    using Publish=std::function<bool(Cell,const Payload&)>;
    struct Status {
        StreamStatus selection;
        size_t ready=0, preparing=0, stagingBytes=0, discarded=0;
        std::string error;
        bool complete()const{return selection.ready()&&ready==selection.resident;}
    };
    AsyncChunkStream(StreamLimits limits,size_t stagingBytes,size_t maxJobs,Prepare prepare);
    ~AsyncChunkStream();
    AsyncChunkStream(const AsyncChunkStream&)=delete;
    AsyncChunkStream& operator=(const AsyncChunkStream&)=delete;
    bool add(Cell,size_t reservation);
    // Dynamic procedural catalog: cancel in-flight work (reservation remains
    // until completion), retire published payload, erase from selector.
    bool remove(Cell,const Streamer::Unload&);
    Status update(std::span<const StreamObserver>,std::span<const Cell> pins,size_t requests,size_t publications,
                  const Publish&,const Streamer::Unload&,size_t publicationBytes=SIZE_MAX);
    bool ready(Cell)const;
    const Status& status()const;
    // Stop/join before destroying reader contexts; release published objects on their owner thread.
    void shutdown(const Streamer::Unload&);
private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
}
