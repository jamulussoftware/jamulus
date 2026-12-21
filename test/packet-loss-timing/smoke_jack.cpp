/*
 * Copyright (c) 2026
 * Author(s): The Jamulus Development Team
 * Licensed under AGPL 3.0 or any later version. See COPYING for details.
 */

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <csignal>
#include <cstring>
#include <jack/jack.h>
#include <string>
#include <thread>

namespace
{
constexpr double           PI      = 3.14159265358979323846;
volatile std::sig_atomic_t stopped = 0;

void Stop ( int ) { stopped = 1; }

struct Ports
{
    jack_port_t*                    out[2];
    jack_port_t*                    in[2];
    unsigned int                    phase = 0;
    std::atomic<unsigned int>       frames{ 0 };
    std::atomic<unsigned int>       size{ 0 };
    std::atomic<unsigned int>       samples{ 0 };
    std::atomic<unsigned int>       peak[2];
    std::atomic<unsigned long long> squares[2];
};

int Process ( jack_nframes_t frames, void* arg )
{
    Ports& ports = *static_cast<Ports*> ( arg );
    ports.size.store ( frames );
    for ( unsigned int channel = 0; channel < 2; channel++ )
    {
        auto*        out       = static_cast<float*> ( jack_port_get_buffer ( ports.out[channel], frames ) );
        auto*        in        = static_cast<float*> ( jack_port_get_buffer ( ports.in[channel], frames ) );
        const double frequency = channel == 0 ? 440.0 : 660.0;
        const double amplitude = channel == 0 ? 0.25 : 0.20;
        double       square    = 0;
        unsigned int peak      = 0;
        for ( jack_nframes_t i = 0; i < frames; i++ )
        {
            out[i]            = static_cast<float> ( amplitude * std::sin ( 2 * PI * frequency * ( ports.phase + i ) / 48000 ) );
            const float value = std::fabs ( in[i] );
            if ( value < 1.0f )
            {
                square += value * value;
                peak = std::max ( peak, static_cast<unsigned int> ( value * 1000000 ) );
            }
        }
        ports.squares[channel].fetch_add ( static_cast<unsigned long long> ( square * 1000000000 ) );
        unsigned int old = ports.peak[channel].load();
        while ( old < peak && !ports.peak[channel].compare_exchange_weak ( old, peak ) )
        {}
    }
    ports.phase += frames;
    ports.samples.fetch_add ( frames );
    ports.frames.fetch_add ( 1 );
    return 0;
}

int Connect ( jack_client_t* client, Ports& ports, const std::string& target )
{
    const char* names[] = { "input left", "input right", "output left", "output right" };
    for ( unsigned int i = 0; i < 2; i++ )
    {
        const std::string input  = target + ":" + names[i];
        const std::string output = target + ":" + names[i + 2];
        if ( !jack_port_by_name ( client, input.c_str() ) || !jack_port_by_name ( client, output.c_str() ) )
        {
            return 1;
        }
        if ( !jack_port_connected_to ( ports.out[i], input.c_str() ) && jack_connect ( client, jack_port_name ( ports.out[i] ), input.c_str() ) != 0 )
        {
            return 1;
        }
        if ( !jack_port_connected_to ( ports.in[i], output.c_str() ) && jack_connect ( client, output.c_str(), jack_port_name ( ports.in[i] ) ) != 0 )
        {
            return 1;
        }
    }
    return 0;
}
} // namespace

int main ( int argc, char** argv )
{
    if ( argc != 2 )
    {
        std::fprintf ( stderr, "usage: smoke_jack <Jamulus JACK client name>\n" );
        return 1;
    }
    Ports          ports;
    jack_status_t  status;
    jack_client_t* client = jack_client_open ( "packet-loss-smoke", JackNullOption, &status );
    if ( client == nullptr )
    {
        std::fprintf ( stderr, "could not open JACK client\n" );
        return 1;
    }
    const char* out[] = { "output left", "output right" };
    const char* in[]  = { "input left", "input right" };
    for ( unsigned int i = 0; i < 2; i++ )
    {
        ports.out[i] = jack_port_register ( client, out[i], JACK_DEFAULT_AUDIO_TYPE, JackPortIsOutput, 0 );
        ports.in[i]  = jack_port_register ( client, in[i], JACK_DEFAULT_AUDIO_TYPE, JackPortIsInput, 0 );
        ports.peak[i].store ( 0 );
        ports.squares[i].store ( 0 );
    }
    jack_set_process_callback ( client, Process, &ports );
    if ( jack_activate ( client ) != 0 )
    {
        std::fprintf ( stderr, "could not activate JACK client\n" );
        jack_client_close ( client );
        return 1;
    }
    const auto rate = jack_get_sample_rate ( client );
    std::printf ( "rate %u\n", rate );
    std::fflush ( stdout );
    if ( rate != 48000 )
    {
        jack_client_close ( client );
        return 1;
    }
    bool               connected          = false;
    unsigned int       previousSamples    = 0;
    unsigned long long previousSquares[2] = { 0, 0 };
    std::signal ( SIGTERM, Stop );
    std::signal ( SIGINT, Stop );
    while ( !stopped )
    {
        if ( !connected && Connect ( client, ports, argv[1] ) == 0 )
        {
            connected = true;
            std::printf ( "connected\n" );
        }
        const unsigned int samples = ports.samples.load();
        if ( samples != 0 )
        {
            const unsigned int       window = samples - previousSamples;
            const unsigned long long left   = ports.squares[0].load();
            const unsigned long long right  = ports.squares[1].load();
            std::printf ( "stats frames=%u size=%u samples=%u left_peak=%.6f right_peak=%.6f left_rms=%.6f right_rms=%.6f left_window_rms=%.6f "
                          "right_window_rms=%.6f\n",
                          ports.frames.load(),
                          ports.size.load(),
                          samples,
                          ports.peak[0].load() / 1000000.0,
                          ports.peak[1].load() / 1000000.0,
                          std::sqrt ( left / ( 1000000000.0 * samples ) ),
                          std::sqrt ( right / ( 1000000000.0 * samples ) ),
                          std::sqrt ( ( left - previousSquares[0] ) / ( 1000000000.0 * std::max ( window, 1u ) ) ),
                          std::sqrt ( ( right - previousSquares[1] ) / ( 1000000000.0 * std::max ( window, 1u ) ) ) );
            previousSamples    = samples;
            previousSquares[0] = left;
            previousSquares[1] = right;
        }
        std::fflush ( stdout );
        std::this_thread::sleep_for ( std::chrono::milliseconds ( 250 ) );
    }
    jack_client_close ( client );
    return 0;
}
