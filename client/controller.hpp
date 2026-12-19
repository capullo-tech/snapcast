/***
    This file is part of snapcast
    Copyright (C) 2014-2025  Johannes Pohl

    This program is free software: you can redistribute it and/or modify
    it under the terms of the GNU General Public License as published by
    the Free Software Foundation, either version 3 of the License, or
    (at your option) any later version.

    This program is distributed in the hope that it will be useful,
    but WITHOUT ANY WARRANTY; without even the implied warranty of
    MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
    GNU General Public License for more details.

    You should have received a copy of the GNU General Public License
    along with this program.  If not, see <http://www.gnu.org/licenses/>.
***/

#pragma once

// local headers
#include "client_connection.hpp"
#include "client_settings.hpp"
#include "common/message/server_settings.hpp"
#include "decoder/decoder.hpp"
#include "player/player.hpp"
#include "stream.hpp"

// 3rd party headers

// standard headers
#include <atomic>
#include <cstdint>
#include <functional>
#include <mutex>
#include <optional>
#include <string>


using namespace std::chrono_literals;

/// Forwards PCM data to the audio player
/**
 * Sets up a connection to the server (using ClientConnection)
 * Sets up the audio decoder and player.
 * Decodes audio (message_type::kWireChunk) and feeds PCM to the audio stream buffer
 * Does timesync with the server
 */
class Controller
{
public:
    /// Client lifecycle state
    enum class State : int
    {
        kDisconnected = 0,
        kConnecting = 1,
        kConnected = 2,
        kPlaying = 3,
        kError = 4
    };

    /// Callback invoked on client state transitions
    using StateCallback = std::function<void(State state, const std::string& message)>;
    /// Callback invoked at ~1 Hz with playback synchronization statistics
    using StatsCallback = std::function<void(const Stream::SyncStats& stats)>;
    /// Callback invoked on a non-real-time thread with pre-volume tapped playback PCM
    using PcmTapCallback = std::function<void(const uint8_t* data, size_t bytes, const SampleFormat& format)>;
    /// Callback invoked when the initial quick time sync round completes ("diff to server")
    using TimeSyncCallback = std::function<void(double diffToServerMs)>;

    /// c'tor
    Controller(boost::asio::io_context& io_context, const ClientSettings& settings);
    /// Start the work
    void start();
    /// Stop the client cleanly
    void stop();
    /// Switch channel mode at runtime (0 = stereo, 1 = left, 2 = right)
    void setChannelMode(int mode);
    /// Output latency of the current route after the platform mixer, in ms (-1 = unknown),
    /// for players that cannot read a presentation timestamp (oboe on OpenSL ES)
    void setOutputLatencyHint(int ms);
    /// Tell the server what this device is doing: @p state_json is a JSON object (e.g. its
    /// output volume and route) that the server keeps for its controllers without reading it.
    /// It is kept here and sent again after every connect, and only to a server that announced
    /// it takes one. Callable from any thread.
    /// @return false if @p state_json is no JSON object
    bool setClientState(const std::string& state_json);
    /// Register state transition callback
    void setStateCallback(StateCallback callback);
    /// Register 1 Hz sync stats callback
    void setStatsCallback(StatsCallback callback);
    /// Register or clear (pass nullptr) a non-blocking pre-volume PCM tap callback
    void setPcmTapCallback(PcmTapCallback callback);
    /// Register callback invoked when initial quick time synchronization completes
    void setTimeSyncCallback(TimeSyncCallback callback);
    /// @return list of supported audio backends
    static std::vector<std::string> getSupportedPlayerNames();

private:
    using MdnsHandler = std::function<void(const boost::system::error_code& ec, const std::string& host, uint16_t port)>;
    void worker();
    void reconnect();
    void browseMdns(const MdnsHandler& handler);
    void scheduleStatsPoll();
    void schedulePcmTapPoll();
    void notifyState(State state, const std::string& message = "");
    void resetPlayer();

    template <typename PlayerType>
    std::unique_ptr<player::Player> createPlayer(ClientSettings::Player& settings, const std::string& player_name);

    void getNextMessage();
    void sendTimeSyncMessage(int quick_syncs);
    /// Send the client state, if there is one and the server takes it. On the io_context only.
    void sendClientState();
    /// Take the channel the server set for this client, if it set one
    void applyServerChannel();

    boost::asio::io_context& io_context_;
#ifdef HAS_OPENSSL
    boost::asio::ssl::context ssl_context_;
#endif
    boost::asio::steady_timer timer_;
    boost::asio::steady_timer stats_timer_;
    boost::asio::steady_timer pcm_tap_timer_;
    ClientSettings settings_;
    SampleFormat sampleFormat_;
    std::unique_ptr<ClientConnection> clientConnection_;
    std::shared_ptr<Stream> stream_;
    std::unique_ptr<decoder::Decoder> decoder_;
    std::unique_ptr<player::Player> player_;
    std::unique_ptr<msg::ServerSettings> serverSettings_;
    std::unique_ptr<msg::CodecHeader> headerChunk_;

    std::atomic<bool> stopping_{false};
    std::atomic<int> channel_mode_{0};
    std::atomic<int> output_latency_hint_ms_{-1};
    std::atomic<bool> pcm_tap_armed_{false};
    std::mutex player_mutex_;
    std::mutex callback_mutex_;
    std::mutex client_state_mutex_;
    std::optional<json> client_state_;
    StateCallback state_callback_;
    StatsCallback stats_callback_;
    PcmTapCallback pcm_tap_callback_;
    TimeSyncCallback time_sync_callback_;
    std::vector<uint8_t> pcm_tap_buf_;
    uint64_t last_stats_seq_{0};
    player::Player::Volume last_volume_{-1.0, true};
};
