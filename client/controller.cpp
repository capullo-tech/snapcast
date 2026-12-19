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

#ifndef NOMINMAX
#define NOMINMAX
#endif // NOMINMAX

// prototype/interface header file
#include "controller.hpp"

// 3rd party headers
#include <boost/asio/post.hpp>

// local headers
#include "decoder/null_decoder.hpp"
#include "decoder/pcm_decoder.hpp"
#if defined(HAS_OGG) && (defined(HAS_TREMOR) || defined(HAS_VORBIS))
#include "decoder/ogg_decoder.hpp"
#endif
#if defined(HAS_FLAC)
#include "decoder/flac_decoder.hpp"
#endif
#if defined(HAS_OPUS)
#include "decoder/opus_decoder.hpp"
#endif

#ifdef HAS_ALSA
#include "player/alsa_player.hpp"
#endif
#ifdef HAS_PULSE
#include "player/pulse_player.hpp"
#endif
#ifdef HAS_OPENSL
#include "player/opensl_player.hpp"
#endif
#ifdef HAS_OBOE
#include "player/oboe_player.hpp"
#endif
#ifdef HAS_COREAUDIO
#include "player/coreaudio_player.hpp"
#endif
#ifdef HAS_WASAPI
#include "player/wasapi_player.hpp"
#endif
#ifdef HAS_PIPEWIRE
#include "player/pipewire_player.hpp"
#endif
#include "player/file_player.hpp"

#include "browseZeroConf/browse_zeroconf.hpp"
#include "common/aixlog.hpp"
#include "common/message/client_info.hpp"
#include "common/message/error.hpp"
#include "common/message/factory.hpp"
#include "common/message/hello.hpp"
#include "common/message/message.hpp"
#include "common/message/server_settings.hpp"
#include "common/message/time.hpp"
#include "common/snap_exception.hpp"
#include "time_provider.hpp"

// standard headers
#include <algorithm>
#include <iostream>
#include <memory>
#include <string>

using namespace std;
using namespace player;

static constexpr auto LOG_TAG = "Controller";
static constexpr auto TIME_SYNC_INTERVAL = 1s;

Controller::Controller(boost::asio::io_context& io_context, const ClientSettings& settings)
    : io_context_(io_context),
#ifdef HAS_OPENSSL
      ssl_context_(boost::asio::ssl::context::tlsv12_client),
#endif
      timer_(io_context), stats_timer_(io_context), pcm_tap_timer_(io_context), settings_(settings), stream_(nullptr), decoder_(nullptr), player_(nullptr), serverSettings_(nullptr)
{
    if (settings_.player.channel == "left")
        channel_mode_ = 1;
    else if (settings_.player.channel == "right")
        channel_mode_ = 2;
    else
        channel_mode_ = 0;
#ifdef HAS_OPENSSL
    if (settings.server.isSsl())
    {
        boost::system::error_code ec;
        if (settings.server.server_certificate.has_value())
        {
            LOG(DEBUG, LOG_TAG) << "Loading server certificate\n";
            ssl_context_.set_default_verify_paths(ec);
            if (ec.failed())
                LOG(WARNING, LOG_TAG) << "Failed to load system certificates: " << ec << "\n";
            if (!settings.server.server_certificate->empty())
            {
                ssl_context_.load_verify_file(settings.server.server_certificate.value().string(), ec);
                if (ec.failed())
                    throw SnapException("Failed to load server certificate: " + settings.server.server_certificate.value().string() + ": " + ec.message());
            }
        }

        if (!settings.server.certificate.empty() && !settings.server.certificate_key.empty())
        {
            if (!settings.server.key_password.empty())
            {
                ssl_context_.set_password_callback(
                    [pw = settings.server.key_password](size_t max_length, boost::asio::ssl::context_base::password_purpose purpose) -> string
                {
                    LOG(DEBUG, LOG_TAG) << "getPassword, purpose: " << purpose << ", max length: " << max_length << "\n";
                    return pw;
                });
            }
            LOG(DEBUG, LOG_TAG) << "Loading certificate file: " << settings.server.certificate << "\n";
            ssl_context_.use_certificate_chain_file(settings.server.certificate.string(), ec);
            if (ec.failed())
                throw SnapException("Failed to load certificate: " + settings.server.certificate.string() + ": " + ec.message());
            LOG(DEBUG, LOG_TAG) << "Loading certificate key file: " << settings.server.certificate_key << "\n";
            ssl_context_.use_private_key_file(settings.server.certificate_key.string(), boost::asio::ssl::context::pem, ec);
            if (ec.failed())
                throw SnapException("Failed to load private key file: " + settings.server.certificate_key.string() + ": " + ec.message());
        }
    }
#endif // HAS_OPENSSL
}

/// Helper to create a player instance
template <typename PlayerType>
std::unique_ptr<Player> Controller::createPlayer(ClientSettings::Player& settings, const std::string& player_name)
{
    if (settings.player_name.empty() || settings.player_name == player_name)
    {
        settings.player_name = player_name;
        return make_unique<PlayerType>(io_context_, settings, stream_);
    }
    return nullptr;
}

std::vector<std::string> Controller::getSupportedPlayerNames()
{
    std::vector<std::string> result;
#ifdef HAS_ALSA
    result.emplace_back(player::ALSA);
#endif
#ifdef HAS_PULSE
    result.emplace_back(player::PULSE);
#endif
#ifdef HAS_OBOE
    result.emplace_back(player::OBOE);
#endif
#ifdef HAS_OPENSL
    result.emplace_back(player::OPENSL);
#endif
#ifdef HAS_COREAUDIO
    result.emplace_back(player::COREAUDIO);
#endif
#ifdef HAS_WASAPI
    result.emplace_back(player::WASAPI);
#endif
#ifdef HAS_PIPEWIRE
    result.emplace_back(player::PIPEWIRE);
#endif
    result.emplace_back(player::FILE);
    return result;
}


void Controller::setStateCallback(StateCallback callback)
{
    std::lock_guard<std::mutex> lock(callback_mutex_);
    state_callback_ = std::move(callback);
}


void Controller::setStatsCallback(StatsCallback callback)
{
    std::lock_guard<std::mutex> lock(callback_mutex_);
    stats_callback_ = std::move(callback);
}


void Controller::setTimeSyncCallback(TimeSyncCallback callback)
{
    std::lock_guard<std::mutex> lock(callback_mutex_);
    time_sync_callback_ = std::move(callback);
}


void Controller::setPcmTapCallback(PcmTapCallback callback)
{
    const bool enable = static_cast<bool>(callback);
    {
        std::lock_guard<std::mutex> lock(callback_mutex_);
        pcm_tap_callback_ = std::move(callback);
    }
    pcm_tap_armed_.store(enable, std::memory_order_release);

    if (stopping_)
        return;

    boost::asio::post(io_context_, [this, enable]()
    {
        if (stopping_)
            return;
        if (stream_)
            stream_->setPcmTapEnabled(enable);
        if (enable)
        {
            if (pcm_tap_buf_.empty())
                pcm_tap_buf_.resize(48000); // ~250 ms @ 48 kHz 16-bit stereo
            schedulePcmTapPoll();
        }
        else
        {
            pcm_tap_timer_.cancel();
        }
    });
}


void Controller::schedulePcmTapPoll()
{
    if (stopping_ || !pcm_tap_armed_.load(std::memory_order_acquire))
        return;

    pcm_tap_timer_.expires_after(20ms);
    pcm_tap_timer_.async_wait([this](const boost::system::error_code& ec)
    {
        if (ec || stopping_ || !pcm_tap_armed_.load(std::memory_order_acquire))
            return;

        if (stream_)
        {
            SampleFormat fmt;
            size_t n = stream_->drainPcmTap(pcm_tap_buf_.data(), pcm_tap_buf_.size(), fmt);
            while (n > 0)
            {
                PcmTapCallback cb;
                {
                    std::lock_guard<std::mutex> lock(callback_mutex_);
                    cb = pcm_tap_callback_;
                }
                if (cb)
                    cb(pcm_tap_buf_.data(), n, fmt);
                if (stopping_ || !pcm_tap_armed_.load(std::memory_order_acquire))
                    return;
                n = stream_->drainPcmTap(pcm_tap_buf_.data(), pcm_tap_buf_.size(), fmt);
            }
        }
        schedulePcmTapPoll();
    });
}


void Controller::notifyState(State state, const std::string& message)
{
    StateCallback cb;
    {
        std::lock_guard<std::mutex> lock(callback_mutex_);
        cb = state_callback_;
    }
    if (cb)
        cb(state, message);
}


void Controller::setChannelMode(int mode)
{
    int clamped = (mode == 1 || mode == 2) ? mode : 0;
    channel_mode_.store(clamped, std::memory_order_relaxed);
    std::lock_guard<std::mutex> lock(player_mutex_);
    if (player_)
        player_->setChannelMode(clamped);
}


void Controller::setOutputLatencyHint(int ms)
{
    int hint = ms < 0 ? -1 : ms;
    output_latency_hint_ms_.store(hint, std::memory_order_relaxed);
    std::lock_guard<std::mutex> lock(player_mutex_);
    if (player_)
        player_->setOutputLatencyHint(hint);
}


bool Controller::setClientState(const std::string& state_json)
{
    json state = json::parse(state_json, nullptr, false);
    if (!state.is_object())
        return false;
    {
        std::lock_guard<std::mutex> lock(client_state_mutex_);
        client_state_ = std::move(state);
    }
    boost::asio::post(io_context_, [this] { sendClientState(); });
    return true;
}


void Controller::sendClientState()
{
    // An older server takes every ClientInfo for a volume and would reset this client's
    if (stopping_ || !clientConnection_ || !serverSettings_ || !serverSettings_->acceptsClientState())
        return;
    std::optional<json> state;
    {
        std::lock_guard<std::mutex> lock(client_state_mutex_);
        state = client_state_;
    }
    if (!state)
        return;
    LOG(INFO, LOG_TAG) << "Sending client state: " << state->dump() << "\n";
    clientConnection_->send(std::make_shared<msg::ClientInfo>(*state), [this](const boost::system::error_code& ec)
    {
        // Not sent: it goes out again after the next Hello
        if (ec && !stopping_)
            LOG(WARNING, LOG_TAG) << "Failed to send client state, error: " << ec.message() << "\n";
    });
}


void Controller::applyServerChannel()
{
    auto channel = serverSettings_->getChannel();
    if (!channel)
        return;
    if (*channel == "stereo")
        setChannelMode(0);
    else if (*channel == "left")
        setChannelMode(1);
    else if (*channel == "right")
        setChannelMode(2);
}


void Controller::resetPlayer()
{
    std::unique_ptr<player::Player> old_player;
    {
        std::lock_guard<std::mutex> lock(player_mutex_);
        old_player = std::move(player_);
    }
    if (old_player)
        old_player->stop();
}


void Controller::scheduleStatsPoll()
{
    if (stopping_)
        return;

    stats_timer_.expires_after(1s);
    stats_timer_.async_wait([this](const boost::system::error_code& ec)
    {
        if (ec || stopping_)
            return;

        if (stream_)
        {
            Stream::SyncStats stats;
            if (stream_->readStats(stats, last_stats_seq_))
            {
                StatsCallback cb;
                {
                    std::lock_guard<std::mutex> lock(callback_mutex_);
                    cb = stats_callback_;
                }
                if (cb)
                    cb(stats);
            }
        }
        scheduleStatsPoll();
    });
}


void Controller::getNextMessage()
{
    if (stopping_ || !clientConnection_)
        return;

    clientConnection_->getNextMessage([this](const boost::system::error_code& ec, std::unique_ptr<msg::BaseMessage> response)
    {
        if (stopping_)
            return;

        if (ec)
        {
            LOG(ERROR, LOG_TAG) << "Error receiving next message: " << ec << "\n";
            notifyState(State::kDisconnected, ec.message());
            reconnect();
            return;
        }

        if (!response)
        {
            return getNextMessage();
        }

        if (response->type == message_type::kWireChunk)
        {
            if (stream_ && decoder_)
            {
                // execute on the io_context to do the (costly) decoding on another thread (if more than one thread is used)
                // boost::asio::post(io_context_, [this, response = std::move(response)]() mutable {
                auto pcmChunk = msg::message_cast<msg::PcmChunk>(std::move(response));
                pcmChunk->format = sampleFormat_;
                // LOG(TRACE, LOG_TAG) << "chunk: " << pcmChunk->payloadSize << ", sampleFormat: " << sampleFormat_.toString() << "\n";
                if (decoder_->decode(pcmChunk.get()))
                {
                    // LOG(TRACE, LOG_TAG) << ", decoded: " << pcmChunk->payloadSize << ", Duration: " << pcmChunk->durationMs() << ", sec: " <<
                    // pcmChunk->timestamp.sec << ", usec: " << pcmChunk->timestamp.usec / 1000 << ", type: " << pcmChunk->type << "\n";
                    stream_->addChunk(std::move(pcmChunk));
                }
                // });
            }
        }
        else if (response->type == message_type::kServerSettings)
        {
            serverSettings_ = msg::message_cast<msg::ServerSettings>(std::move(response));
            LOG(INFO, LOG_TAG) << "ServerSettings - buffer: " << serverSettings_->getBufferMs() << ", latency: " << serverSettings_->getLatency()
                               << ", volume: " << serverSettings_->getVolume() << ", muted: " << serverSettings_->isMuted()
                               << ", channel: " << serverSettings_->getChannel().value_or("-") << "\n";
            if (stream_)
            {
                stream_->setBufferLen(std::max(0, serverSettings_->getBufferMs() - serverSettings_->getLatency() - settings_.player.latency));
            }
            applyServerChannel();
            std::lock_guard<std::mutex> lock(player_mutex_);
            if (player_)
            {
                player_->setVolume({serverSettings_->getVolume() / 100., serverSettings_->isMuted()});
            }
        }
        else if (response->type == message_type::kCodecHeader)
        {
            try
            {
                headerChunk_ = msg::message_cast<msg::CodecHeader>(std::move(response));
                decoder_.reset(nullptr);
                resetPlayer();
                stream_ = nullptr;
                last_stats_seq_ = 0;

                if (headerChunk_->codec == "pcm")
                    decoder_ = make_unique<decoder::PcmDecoder>();
#if defined(HAS_OGG) && (defined(HAS_TREMOR) || defined(HAS_VORBIS))
                else if (headerChunk_->codec == "ogg")
                    decoder_ = make_unique<decoder::OggDecoder>();
#endif
#if defined(HAS_FLAC)
                else if (headerChunk_->codec == "flac")
                    decoder_ = make_unique<decoder::FlacDecoder>();
#endif
#if defined(HAS_OPUS)
                else if (headerChunk_->codec == "opus")
                    decoder_ = make_unique<decoder::OpusDecoder>();
#endif
                else if (headerChunk_->codec == "null")
                    decoder_ = make_unique<decoder::NullDecoder>();
                else
                    throw SnapException("codec not supported: \"" + headerChunk_->codec + "\"");

                sampleFormat_ = decoder_->setHeader(headerChunk_.get());
                LOG(INFO, LOG_TAG) << "Codec: " << headerChunk_->codec << ", sampleformat: " << sampleFormat_.toString() << "\n";

                stream_ = make_shared<Stream>(sampleFormat_, settings_.player.sample_format);
                stream_->setBufferLen(std::max(0, serverSettings_->getBufferMs() - serverSettings_->getLatency() - settings_.player.latency));
                if (pcm_tap_armed_.load(std::memory_order_acquire))
                    stream_->setPcmTapEnabled(true);

                std::unique_ptr<Player> new_player;
#ifdef HAS_ALSA
                if (!new_player)
                    new_player = createPlayer<AlsaPlayer>(settings_.player, player::ALSA);
#endif
#ifdef HAS_PULSE
                if (!new_player)
                    new_player = createPlayer<PulsePlayer>(settings_.player, player::PULSE);
#endif
#ifdef HAS_OBOE
                if (!new_player)
                    new_player = createPlayer<OboePlayer>(settings_.player, player::OBOE);
#endif
#ifdef HAS_OPENSL
                if (!new_player)
                    new_player = createPlayer<OpenslPlayer>(settings_.player, player::OPENSL);
#endif
#ifdef HAS_COREAUDIO
                if (!new_player)
                    new_player = createPlayer<CoreAudioPlayer>(settings_.player, player::COREAUDIO);
#endif
#ifdef HAS_WASAPI
                if (!new_player)
                    new_player = createPlayer<WASAPIPlayer>(settings_.player, player::WASAPI);
#endif
#ifdef HAS_PIPEWIRE
                if (!new_player)
                    new_player = createPlayer<PipeWirePlayer>(settings_.player, player::PIPEWIRE);
#endif
                if (!new_player && (settings_.player.player_name == player::FILE))
                    new_player = createPlayer<FilePlayer>(settings_.player, player::FILE);

                if (!new_player)
                    throw SnapException("No audio player support" + (settings_.player.player_name.empty() ? "" : " for: " + settings_.player.player_name));

                new_player->setChannelMode(channel_mode_.load(std::memory_order_relaxed));
                new_player->setOutputLatencyHint(output_latency_hint_ms_.load(std::memory_order_relaxed));
                new_player->setVolumeCallback([this](const Player::Volume& volume)
                {
                    if (stopping_ || !clientConnection_)
                        return;
                    // Cache the last volume and check if it really changed in the player's volume callback
                    if (volume != last_volume_)
                    {
                        last_volume_ = volume;
                        auto info = std::make_shared<msg::ClientInfo>();
                        info->setVolume(static_cast<uint16_t>(volume.volume * 100.));
                        info->setMuted(volume.mute);
                        clientConnection_->send(info, [this](const boost::system::error_code& ec)
                        {
                            if (stopping_)
                                return;
                            if (ec)
                            {
                                LOG(ERROR, LOG_TAG) << "Failed to send client info, error: " << ec.message() << "\n";
                                notifyState(State::kDisconnected, ec.message());
                                reconnect();
                                return;
                            }
                        });
                    }
                });
                new_player->start();
                new_player->setVolume({serverSettings_->getVolume() / 100., serverSettings_->isMuted()});
                {
                    std::lock_guard<std::mutex> lock(player_mutex_);
                    player_ = std::move(new_player);
                }
                notifyState(State::kPlaying, headerChunk_->codec + " " + sampleFormat_.toString());
            }
            catch (const std::exception& e)
            {
                LOG(ERROR, LOG_TAG) << "Exception handling codec header: " << e.what() << "\n";
                notifyState(State::kError, e.what());
                return;
            }
        }
        else if (response->type == message_type::kError)
        {
            auto error = msg::message_cast<msg::Error>(std::move(response));
            LOG(ERROR, LOG_TAG) << "Received error: " << error->error << ", message: " << error->message << ", code: " << error->code << "\n";
            notifyState(State::kError, error->message);
        }
        else
        {
            LOG(WARNING, LOG_TAG) << "Unexpected message received, type: " << response->type << "\n";
        }
        getNextMessage();
    });
}


void Controller::sendTimeSyncMessage(int quick_syncs)
{
    if (stopping_ || !clientConnection_)
        return;

    auto timeReq = std::make_shared<msg::Time>();
    clientConnection_->sendRequest<msg::Time>(timeReq, 2s,
                                              [this, quick_syncs](const boost::system::error_code& ec, const std::unique_ptr<msg::Time>& response) mutable
    {
        if (stopping_)
            return;

        if (ec)
        {
            LOG(ERROR, LOG_TAG) << "Time sync request failed: " << ec.message() << "\n";
            notifyState(State::kDisconnected, ec.message());
            reconnect();
            return;
        }
        else
        {
            TimeProvider::getInstance().setDiff(response->latency, response->received - response->sent);
        }

        std::chrono::microseconds next = TIME_SYNC_INTERVAL;
        if (quick_syncs > 0)
        {
            if (--quick_syncs == 0)
            {
                const double diff_ms = static_cast<double>(TimeProvider::getInstance().getDiffToServer<chronos::usec>().count()) / 1000.0;
                LOG(INFO, LOG_TAG) << "diff to server [ms]: " << static_cast<float>(diff_ms) << "\n";
                TimeSyncCallback cb;
                {
                    std::lock_guard<std::mutex> lock(callback_mutex_);
                    cb = time_sync_callback_;
                }
                if (cb)
                    cb(diff_ms);
            }
            next = 100us;
        }
        timer_.expires_after(next);
        timer_.async_wait([this, quick_syncs](const boost::system::error_code& ec)
        {
            if (!ec && !stopping_)
            {
                sendTimeSyncMessage(quick_syncs);
            }
        });
    });
}

void Controller::browseMdns(const MdnsHandler& handler)
{
    if (stopping_)
        return;
#ifdef HAS_MDNS
    try
    {
        BrowseZeroConf browser;
        mDNSResult avahiResult;
        if (browser.browse(settings_.server.uri.host, avahiResult, 1000))
        {
            string host = avahiResult.ip;
            uint16_t port = avahiResult.port;
            if (avahiResult.ip_version == IPVersion::IPv6)
                host += "%" + cpt::to_string(avahiResult.iface_idx);
            handler({}, host, port);
            return;
        }
    }
    catch (const std::exception& e)
    {
        LOG(ERROR, LOG_TAG) << "Exception: " << e.what() << "\n";
    }

    timer_.expires_after(500ms);
    timer_.async_wait([this, handler](const boost::system::error_code& ec)
    {
        if (stopping_)
            return;
        if (!ec)
        {
            browseMdns(handler);
        }
        else
        {
            handler(ec, "", 0);
        }
    });
#else
    handler(boost::asio::error::operation_not_supported, "", 0);
#endif
}

void Controller::start()
{
    stopping_ = false;
    last_stats_seq_ = 0;
    last_volume_ = {-1.0, true};
    scheduleStatsPoll();

    auto connect = [this]()
    {
        if (stopping_)
            return;
        if (settings_.server.uri.scheme == "ws")
            clientConnection_ = make_unique<ClientConnectionWs>(io_context_, settings_.server);
#ifdef HAS_OPENSSL
        else if (settings_.server.uri.scheme == "wss")
            clientConnection_ = make_unique<ClientConnectionWss>(io_context_, ssl_context_, settings_.server);
#endif
        else
            clientConnection_ = make_unique<ClientConnectionTcp>(io_context_, settings_.server);
        worker();
    };

    // mDNS service names start (unlike host names) with "_"
    if (settings_.server.uri.host.empty() || (settings_.server.uri.host[0] == '_'))
    {
        browseMdns([this, connect = std::move(connect)](const boost::system::error_code& ec, const std::string& host, uint16_t port)
        {
            if (stopping_)
                return;
            if (ec)
            {
                LOG(ERROR, LOG_TAG) << "Failed to browse MDNS, error: " << ec.message() << "\n";
                notifyState(State::kError, ec.message());
            }
            else
            {
                settings_.server.uri.host = host;
                settings_.server.uri.port = port;
                LOG(INFO, LOG_TAG) << "Found server " << settings_.server.uri.host << ":" << settings_.server.uri.port.value() << "\n";
                connect();
            }
        });
    }
    else
    {
        connect();
    }
}


void Controller::stop()
{
    if (stopping_.exchange(true))
        return;
    LOG(DEBUG, LOG_TAG) << "Stopping\n";
    timer_.cancel();
    stats_timer_.cancel();
    pcm_tap_timer_.cancel();
    pcm_tap_armed_.store(false, std::memory_order_release);
    if (stream_)
        stream_->setPcmTapEnabled(false);
    if (clientConnection_)
        clientConnection_->disconnect();
    resetPlayer();
    stream_.reset();
    decoder_.reset();
    notifyState(State::kDisconnected, "");
}

void Controller::reconnect()
{
    if (stopping_)
        return;

    LOG(INFO, LOG_TAG) << "Reconnecting\n";
    timer_.cancel();
    if (clientConnection_)
        clientConnection_->disconnect();
    resetPlayer();
    stream_.reset();
    decoder_.reset();
    last_stats_seq_ = 0;
    timer_.expires_after(1s);
    timer_.async_wait([this](const boost::system::error_code& ec)
    {
        if (!ec && !stopping_)
        {
            worker();
        }
    });
}

void Controller::worker()
{
    if (stopping_ || !clientConnection_)
        return;

    notifyState(State::kConnecting, "");
    clientConnection_->connect([this](const boost::system::error_code& ec)
    {
        if (stopping_)
            return;

        if (!ec)
        {
            // LOG(INFO, LOG_TAG) << "Connected!\n";
            string macAddress = clientConnection_->getMacAddress();
            if (settings_.host_id.empty())
                settings_.host_id = ::getHostId(macAddress);

            // Start receiver loop
            getNextMessage();

            // Say hello to the server
            std::optional<msg::Hello::Auth> auth;
            if (settings_.server.auth.has_value())
                auth = msg::Hello::Auth{settings_.server.auth->scheme, settings_.server.auth->param};
            auto hello = std::make_shared<msg::Hello>(macAddress, settings_.host_id, settings_.instance, auth);
            clientConnection_->sendRequest(hello, 2s, [this](const boost::system::error_code& ec, std::unique_ptr<msg::BaseMessage> response) mutable
            {
                if (stopping_)
                    return;

                if (ec)
                {
                    LOG(ERROR, LOG_TAG) << "Failed to send hello request, error: " << ec.message() << "\n";
                    notifyState(State::kDisconnected, ec.message());
                    reconnect();
                    return;
                }
                else
                {
                    if (response->type == message_type::kError)
                    {
                        auto error_msg = msg::message_cast<msg::Error>(std::move(response));
                        LOG(ERROR, LOG_TAG) << "Received error repsonse to hello request: " << error_msg->error << ", code: " << error_msg->code
                                            << ", message: " << error_msg->message << "\n";
                        notifyState(State::kError, error_msg->message);
                        // reconnect();
                        return;
                    }
                    else if (response->type != message_type::kServerSettings)
                    {
                        LOG(ERROR, LOG_TAG) << "Received unexpected message type as repsonse to hello request: " << response->type << "\n";
                        notifyState(State::kDisconnected, "Unexpected hello response");
                        reconnect();
                        return;
                    }

                    serverSettings_ = msg::message_cast<msg::ServerSettings>(std::move(response));
                    LOG(INFO, LOG_TAG) << "ServerSettings - buffer: " << serverSettings_->getBufferMs() << ", latency: " << serverSettings_->getLatency()
                                       << ", volume: " << serverSettings_->getVolume() << ", muted: " << serverSettings_->isMuted()
                                       << ", channel: " << serverSettings_->getChannel().value_or("-") << "\n";
                    applyServerChannel();

                    notifyState(State::kConnected, "");
                    sendClientState();

                    // Do initial time sync with the server
                    sendTimeSyncMessage(50);
                }
            });
        }
        else
        {
            LOG(ERROR, LOG_TAG) << "Error: " << ec.message() << "\n";
            notifyState(State::kDisconnected, ec.message());
            reconnect();
        }
    });
}
