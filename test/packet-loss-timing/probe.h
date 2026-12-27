// Copyright (c) 2026
// Author(s): The Jamulus Development Team
// Licensed under AGPL 3.0 or any later version. See COPYING for details.

#pragma once

#include <cstddef>
#include <cstdint>

#ifdef PACKET_LOSS_TIMING
#    include <array>
#    include <atomic>
#    include <chrono>
#    include <condition_variable>
#    include <fstream>
#    include <functional>
#    include <memory>
#    include <mutex>
#    include <string>
#    include <thread>
#endif

namespace PacketLossTiming
{
enum class Endpoint
{
    Client,
    Server,
    Calibration
};

enum class Probe
{
    Callback,
    JackCallback,
    GetData,
    ReceiveRaw,
    ServerMutex,
    PutAudio
};

constexpr size_t PROBE_COUNT = 6;

enum class Codec
{
    Unknown,
    Raw,
    Opus
};

struct Context
{
    int      channel       = -1;
    int      frame_samples = 0;
    int      thread_mode   = 0;
    int      clients       = 0;
    int      thread        = 0;
    uint64_t deadline_ns   = 0;
};

#ifdef PACKET_LOSS_TIMING
enum class Mode
{
    Disabled,
    ProbeOnly,
    Record
};

struct Token
{
    Endpoint endpoint = Endpoint::Calibration;
    Probe    probe    = Probe::Callback;
    Context  context;
    uint64_t start_ns    = 0;
    uint64_t interval_ns = 0;
};

struct Sample
{
    Token    token;
    uint64_t duration_ns = 0;
    int      status      = -1;
    Codec    codec       = Codec::Unknown;
};

struct Stats
{
    std::array<uint64_t, PROBE_COUNT> seen              = {};
    std::array<uint64_t, PROBE_COUNT> retained          = {};
    uint64_t                          dropped           = 0;
    uint64_t                          dropped_callbacks = 0;
    uint64_t                          overruns          = 0;
    uint64_t                          interval_overruns = 0;
    uint64_t                          driver_errors     = 0;
    bool                              complete          = true;
};

class Recorder
{
public:
    explicit Recorder ( Mode mode, const std::string& output = "", size_t capacity = 262144, bool automatic = false );
    ~Recorder();
    Recorder ( const Recorder& )            = delete;
    Recorder& operator= ( const Recorder& ) = delete;

    Token begin ( Endpoint endpoint, Probe probe, const Context& context = Context() );
    void  end ( const Token& token, int status = -1, Codec codec = Codec::Unknown );
    bool  finish();
    void  drain();
    Stats stats();
    Mode  mode() const { return eMode; }
    void  driverError() { iDriverErrors.fetch_add ( 1, std::memory_order_relaxed ); }

private:
    struct Slot
    {
        std::atomic<size_t> sequence{ 0 };
        Sample              sample;
    };

    bool enqueue ( const Sample& sample );
    void drainLocked();
    void writer();
    void writeStatus ( const Stats& stats );
    void reportError();
    void writeSample ( const Sample& sample );

    const Mode                                         eMode;
    const size_t                                       iCapacity;
    const std::string                                  strOutput;
    std::unique_ptr<Slot[]>                            ring;
    std::atomic<size_t>                                iRead{ 0 };
    std::atomic<size_t>                                iWrite{ 0 };
    std::array<std::atomic<uint64_t>, 3 * PROBE_COUNT> previous{};
    std::array<std::atomic<uint64_t>, PROBE_COUNT>     seen{};
    std::array<std::atomic<uint64_t>, PROBE_COUNT>     retained{};
    std::atomic<uint64_t>                              iDropped{ 0 };
    std::atomic<uint64_t>                              iDroppedCallbacks{ 0 };
    std::atomic<uint64_t>                              iOverruns{ 0 };
    std::atomic<uint64_t>                              iIntervalOverruns{ 0 };
    std::atomic<uint64_t>                              iDriverErrors{ 0 };
    std::mutex                                         drainMutex;
    std::mutex                                         waitMutex;
    std::condition_variable                            waitCondition;
    bool                                               bStop = false;
    std::atomic<bool>                                  bFinished{ false };
    std::atomic<bool>                                  bError{ false };
    std::string                                        strError;
    std::ofstream                                      output;
    std::thread                                        thread;
};

Token begin ( Endpoint endpoint, Probe probe, const Context& context = Context() );
void  end ( const Token& token, int status = -1, Codec codec = Codec::Unknown );
bool  finish();
void  driverError();

inline int threadId() { return static_cast<int> ( std::hash<std::thread::id>{}( std::this_thread::get_id() ) ); }

inline Context context ( int frames, int channel = -1, int mode = 0, int clients = 0, int thread = 0 )
{
    Context value;
    value.frame_samples = frames;
    value.channel       = channel;
    value.thread_mode   = mode;
    value.clients       = clients;
    value.thread        = thread;
    value.deadline_ns   = frames > 0 ? static_cast<uint64_t> ( frames ) * 1000000000 / 48000 : 0;
    return value;
}

class Scope
{
public:
    Scope ( Endpoint endpoint, Probe probe, const Context& value ) : token ( begin ( endpoint, probe, value ) ) {}
    ~Scope() { end(); }
    Scope ( const Scope& )            = delete;
    Scope& operator= ( const Scope& ) = delete;
    void   end ( int status = -1, Codec codec = Codec::Unknown )
    {
        if ( !finished )
        {
            PacketLossTiming::end ( token, status, codec );
            finished = true;
        }
    }
    Context& context() { return token.context; }

private:
    Token token;
    bool  finished = false;
};

#    define JAMULUS_TIMING_SCOPE( name, endpoint, probe, frames, channel, mode, clients, thread ) \
        PacketLossTiming::Scope name ( PacketLossTiming::Endpoint::endpoint, \
                                       PacketLossTiming::Probe::probe, \
                                       PacketLossTiming::context ( frames, channel, mode, clients, thread ) )
#    define JAMULUS_TIMING_END( name, status, codec )   name.end ( status, PacketLossTiming::Codec::codec )
#    define JAMULUS_TIMING_CODEC( name, status, codec ) name.end ( status, codec )
#    define JAMULUS_TIMING_FIELD( name, field, value )  name.context().field = value
#    define JAMULUS_TIMING_DRIVER()                     PacketLossTiming::driverError()
#    define JAMULUS_TIMING_THREAD()                     PacketLossTiming::threadId()
#    define JAMULUS_TIMING_VALUE( statement )           statement

#else

struct Token
{};

inline Token begin ( Endpoint, Probe, const Context& = Context() ) { return Token(); }
inline void  end ( const Token&, int = -1, Codec = Codec::Unknown ) {}
inline bool  finish() { return true; }
inline void  driverError() {}

#    define JAMULUS_TIMING_SCOPE( name, endpoint, probe, frames, channel, mode, clients, thread )
#    define JAMULUS_TIMING_END( name, status, codec )
#    define JAMULUS_TIMING_CODEC( name, status, codec )
#    define JAMULUS_TIMING_FIELD( name, field, value )
#    define JAMULUS_TIMING_DRIVER()
#    define JAMULUS_TIMING_THREAD() 0
#    define JAMULUS_TIMING_VALUE( statement )

#endif
} // namespace PacketLossTiming
