// Copyright (c) 2026
// Author(s): The Jamulus Development Team
// Licensed under AGPL 3.0 or any later version. See COPYING for details.

#include "probe.h"

#ifdef PACKET_LOSS_TIMING

#    include <cstdio>
#    include <cstdlib>
#    include <cerrno>
#    include <stdexcept>
#    include <sys/stat.h>

namespace PacketLossTiming
{
namespace
{
size_t index ( Probe probe ) { return static_cast<size_t> ( probe ); }

size_t previousIndex ( Endpoint endpoint, Probe probe ) { return static_cast<size_t> ( endpoint ) * PROBE_COUNT + index ( probe ); }

bool callback ( Probe probe ) { return probe == Probe::Callback || probe == Probe::JackCallback; }

const char* endpointName ( Endpoint endpoint )
{
    switch ( endpoint )
    {
    case Endpoint::Client:
        return "client";
    case Endpoint::Server:
        return "server";
    case Endpoint::Calibration:
        return "calibration";
    }
    return "unknown";
}

const char* probeName ( Probe probe )
{
    switch ( probe )
    {
    case Probe::Callback:
        return "callback";
    case Probe::JackCallback:
        return "jack-callback";
    case Probe::GetData:
        return "get-data";
    case Probe::ReceiveRaw:
        return "receive-raw";
    case Probe::ServerMutex:
        return "server-mutex";
    case Probe::PutAudio:
        return "put-audio";
    }
    return "unknown";
}

const char* codecName ( Codec codec )
{
    switch ( codec )
    {
    case Codec::Unknown:
        return "unknown";
    case Codec::Raw:
        return "raw";
    case Codec::Opus:
        return "opus";
    }
    return "unknown";
}

const char* modeName ( Mode mode )
{
    switch ( mode )
    {
    case Mode::Disabled:
        return "disabled";
    case Mode::ProbeOnly:
        return "probe-only";
    case Mode::Record:
        return "record";
    }
    return "unknown";
}

uint64_t now()
{
    return static_cast<uint64_t> (
        std::chrono::duration_cast<std::chrono::nanoseconds> ( std::chrono::steady_clock::now().time_since_epoch() ).count() );
}

bool removeRegularFile ( const std::string& path )
{
    struct stat info;
    if ( stat ( path.c_str(), &info ) != 0 )
    {
        return errno == ENOENT;
    }
#    ifdef _WIN32
    const bool regular = ( info.st_mode & _S_IFMT ) == _S_IFREG;
#    else
    const bool regular = S_ISREG ( info.st_mode );
#    endif
    return !regular || std::remove ( path.c_str() ) == 0;
}

bool clearStatus ( const std::string& path )
{
    if ( removeRegularFile ( path ) )
    {
        return true;
    }
    std::ofstream status ( path, std::ios::out | std::ios::trunc );
    status << "{\"complete\":false}\n";
    status.close();
    return static_cast<bool> ( status );
}

Mode environmentMode()
{
    const char* value = std::getenv ( "JAMULUS_PACKET_LOSS_PROBE" );
    if ( value == nullptr || std::string ( value ) == "disabled" )
    {
        return Mode::Disabled;
    }
    if ( std::string ( value ) == "probe-only" )
    {
        return Mode::ProbeOnly;
    }
    if ( std::string ( value ) == "record" )
    {
        return Mode::Record;
    }
    std::fprintf ( stderr, "packet-loss timing: invalid JAMULUS_PACKET_LOSS_PROBE: %s\n", value );
    return Mode::Disabled;
}

Recorder& global()
{
    static Recorder recorder ( environmentMode(),
                               std::getenv ( "JAMULUS_PACKET_LOSS_PROBE_OUTPUT" ) ? std::getenv ( "JAMULUS_PACKET_LOSS_PROBE_OUTPUT" ) : "",
                               262144,
                               true );
    return recorder;
}

struct Initialiser
{
    Initialiser() { global(); }
} initialiser;
} // namespace

Recorder::Recorder ( Mode mode, const std::string& path, size_t capacity, bool automatic ) :
    eMode ( mode ),
    iCapacity ( capacity ),
    strOutput ( path )
{
    for ( auto& value : previous )
    {
        value.store ( 0, std::memory_order_relaxed );
    }
    for ( size_t i = 0; i < seen.size(); ++i )
    {
        seen[i].store ( 0, std::memory_order_relaxed );
        retained[i].store ( 0, std::memory_order_relaxed );
    }
    if ( eMode != Mode::Record )
    {
        return;
    }
    if ( iCapacity < 2 || ( iCapacity & ( iCapacity - 1 ) ) != 0 )
    {
        throw std::invalid_argument ( "packet-loss timing capacity must be a power of two >= 2" );
    }
    ring.reset ( new Slot[iCapacity] );
    for ( size_t i = 0; i < iCapacity; ++i )
    {
        ring[i].sequence.store ( i, std::memory_order_relaxed );
    }
    if ( strOutput.empty() )
    {
        bError.store ( true );
        strError = "record mode requires JAMULUS_PACKET_LOSS_PROBE_OUTPUT";
        return;
    }
    if ( !clearStatus ( strOutput + ".status.json" ) )
    {
        bError.store ( true );
        strError = "cannot clear timing status: " + strOutput + ".status.json";
        return;
    }
    output.open ( strOutput, std::ios::out | std::ios::trunc );
    if ( !output )
    {
        bError.store ( true );
        strError = "cannot open timing output: " + strOutput;
        return;
    }
    if ( automatic )
    {
        try
        {
            thread = std::thread ( &Recorder::writer, this );
        }
        catch ( const std::system_error& error )
        {
            bError.store ( true );
            strError = error.what();
        }
    }
}

Recorder::~Recorder() { finish(); }

Token Recorder::begin ( Endpoint endpoint, Probe probe, const Context& context )
{
    Token token;
    if ( eMode == Mode::Disabled )
    {
        return token;
    }
    token.endpoint = endpoint;
    token.probe    = probe;
    token.context  = context;
    token.start_ns = now();
    if ( callback ( probe ) )
    {
        const uint64_t previous_ns = previous[previousIndex ( endpoint, probe )].exchange ( token.start_ns, std::memory_order_relaxed );
        if ( previous_ns != 0 )
        {
            token.interval_ns = token.start_ns - previous_ns;
        }
    }
    return token;
}

void Recorder::end ( const Token& token, int status, Codec codec )
{
    if ( eMode == Mode::Disabled )
    {
        return;
    }
    const uint64_t end_ns = now();
    if ( eMode != Mode::Record || bError.load() )
    {
        return;
    }
    Sample sample;
    sample.token       = token;
    sample.duration_ns = end_ns - token.start_ns;
    sample.status      = status;
    sample.codec       = codec;
    if ( token.context.deadline_ns != 0 && sample.duration_ns > token.context.deadline_ns )
    {
        iOverruns.fetch_add ( 1, std::memory_order_relaxed );
    }
    if ( token.context.deadline_ns != 0 && token.interval_ns > token.context.deadline_ns )
    {
        iIntervalOverruns.fetch_add ( 1, std::memory_order_relaxed );
    }
    seen[index ( token.probe )].fetch_add ( 1, std::memory_order_relaxed );
    if ( !enqueue ( sample ) )
    {
        iDropped.fetch_add ( 1, std::memory_order_relaxed );
        if ( callback ( token.probe ) )
        {
            iDroppedCallbacks.fetch_add ( 1, std::memory_order_relaxed );
        }
    }
}

bool Recorder::enqueue ( const Sample& sample )
{
    size_t position = iWrite.load ( std::memory_order_relaxed );
    for ( ;; )
    {
        Slot&          slot       = ring[position & ( iCapacity - 1 )];
        const size_t   sequence   = slot.sequence.load ( std::memory_order_acquire );
        const intptr_t difference = static_cast<intptr_t> ( sequence ) - static_cast<intptr_t> ( position );
        if ( difference < 0 )
        {
            return false;
        }
        if ( difference > 0 )
        {
            position = iWrite.load ( std::memory_order_relaxed );
            continue;
        }
        if ( iWrite.compare_exchange_weak ( position, position + 1, std::memory_order_relaxed ) )
        {
            slot.sample = sample;
            slot.sequence.store ( position + 1, std::memory_order_release );
            retained[index ( sample.token.probe )].fetch_add ( 1, std::memory_order_relaxed );
            return true;
        }
    }
}

void Recorder::drain()
{
    std::lock_guard<std::mutex> lock ( drainMutex );
    drainLocked();
}

void Recorder::drainLocked()
{
    if ( eMode != Mode::Record || bError.load() )
    {
        return;
    }
    size_t position = iRead.load ( std::memory_order_relaxed );
    for ( ;; )
    {
        Slot& slot = ring[position & ( iCapacity - 1 )];
        if ( slot.sequence.load ( std::memory_order_acquire ) != position + 1 )
        {
            return;
        }
        writeSample ( slot.sample );
        slot.sequence.store ( position + iCapacity, std::memory_order_release );
        iRead.store ( ++position, std::memory_order_release );
    }
}

void Recorder::writer()
{
    std::unique_lock<std::mutex> lock ( waitMutex );
    while ( !bStop )
    {
        waitCondition.wait_for ( lock, std::chrono::milliseconds ( 25 ), [this] { return bStop; } );
        if ( !bStop )
        {
            lock.unlock();
            drain();
            lock.lock();
        }
    }
}

void Recorder::writeSample ( const Sample& sample )
{
    const Token& token = sample.token;
    output << "{\"timestamp_ns\":" << token.start_ns << ",\"endpoint\":\"" << endpointName ( token.endpoint ) << "\",\"probe\":\""
           << probeName ( token.probe ) << "\",\"duration_ns\":" << sample.duration_ns << ",\"interval_ns\":" << token.interval_ns
           << ",\"deadline_ns\":" << token.context.deadline_ns
           << ",\"overrun\":" << ( token.context.deadline_ns != 0 && sample.duration_ns > token.context.deadline_ns ? "true" : "false" )
           << ",\"interval_overrun\":" << ( token.context.deadline_ns != 0 && token.interval_ns > token.context.deadline_ns ? "true" : "false" )
           << ",\"channel\":" << token.context.channel << ",\"frame_samples\":" << token.context.frame_samples
           << ",\"thread_mode\":" << token.context.thread_mode << ",\"clients\":" << token.context.clients << ",\"thread\":" << token.context.thread
           << ",\"status\":" << sample.status << ",\"codec\":\"" << codecName ( sample.codec ) << "\"}\n";
}

Stats Recorder::stats()
{
    Stats stats;
    for ( size_t i = 0; i < seen.size(); ++i )
    {
        stats.seen[i]     = seen[i].load ( std::memory_order_relaxed );
        stats.retained[i] = retained[i].load ( std::memory_order_relaxed );
    }
    stats.dropped           = iDropped.load ( std::memory_order_relaxed );
    stats.dropped_callbacks = iDroppedCallbacks.load ( std::memory_order_relaxed );
    stats.overruns          = iOverruns.load ( std::memory_order_relaxed );
    stats.interval_overruns = iIntervalOverruns.load ( std::memory_order_relaxed );
    stats.driver_errors     = iDriverErrors.load ( std::memory_order_relaxed );
    stats.complete = !bError.load() && stats.dropped == 0 && iRead.load ( std::memory_order_relaxed ) == iWrite.load ( std::memory_order_relaxed );
    return stats;
}

bool Recorder::finish()
{
    if ( bFinished.exchange ( true ) )
    {
        return stats().complete;
    }
    if ( eMode != Mode::Record )
    {
        return true;
    }
    if ( thread.joinable() )
    {
        {
            std::lock_guard<std::mutex> lock ( waitMutex );
            bStop = true;
        }
        waitCondition.notify_one();
        thread.join();
    }
    drain();
    if ( !bError.load() )
    {
        output.flush();
        if ( !output )
        {
            bError.store ( true );
            strError = "cannot write timing output: " + strOutput;
        }
    }
    if ( !strOutput.empty() )
    {
        writeStatus ( stats() );
    }
    const Stats final = stats();
    if ( !bError.load() && !final.complete )
    {
        std::fprintf ( stderr,
                       "packet-loss timing: incomplete: dropped=%llu, callbacks=%llu, pending=%llu\n",
                       static_cast<unsigned long long> ( final.dropped ),
                       static_cast<unsigned long long> ( final.dropped_callbacks ),
                       static_cast<unsigned long long> ( iWrite.load() - iRead.load() ) );
    }
    if ( bError.load() )
    {
        reportError();
    }
    return final.complete;
}

void Recorder::writeStatus ( const Stats& stats )
{
    const std::string path = strOutput + ".status.json";
    const std::string temp = path + ".tmp";
    std::ofstream     status ( temp, std::ios::out | std::ios::trunc );
    status << "{\"mode\":\"" << modeName ( eMode ) << "\",\"complete\":" << ( stats.complete ? "true" : "false" ) << ",\"dropped\":" << stats.dropped
           << ",\"dropped_callbacks\":" << stats.dropped_callbacks << ",\"overruns\":" << stats.overruns
           << ",\"interval_overruns\":" << stats.interval_overruns << ",\"driver_errors\":" << stats.driver_errors << ",\"seen\":{";
    for ( size_t i = 0; i < stats.seen.size(); ++i )
    {
        status << ( i == 0 ? "" : "," ) << "\"" << probeName ( static_cast<Probe> ( i ) ) << "\":" << stats.seen[i];
    }
    status << "},\"retained\":{";
    for ( size_t i = 0; i < stats.retained.size(); ++i )
    {
        status << ( i == 0 ? "" : "," ) << "\"" << probeName ( static_cast<Probe> ( i ) ) << "\":" << stats.retained[i];
    }
    status << "}}\n";
    status.flush();
    status.close();
    if ( status && std::rename ( temp.c_str(), path.c_str() ) == 0 )
    {
        return;
    }
    removeRegularFile ( temp );
    if ( !bError.load() )
    {
        bError.store ( true );
        strError = "cannot write timing status: " + path;
    }
}

void Recorder::reportError() { std::fprintf ( stderr, "packet-loss timing: %s\n", strError.c_str() ); }

Token begin ( Endpoint endpoint, Probe probe, const Context& context ) { return global().begin ( endpoint, probe, context ); }

void end ( const Token& token, int status, Codec codec ) { global().end ( token, status, codec ); }

bool finish() { return global().finish(); }

void driverError() { global().driverError(); }
} // namespace PacketLossTiming

#endif
