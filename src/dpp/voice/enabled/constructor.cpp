/************************************************************************************
 *
 * D++, A Lightweight C++ library for Discord
 *
 * SPDX-License-Identifier: Apache-2.0
 * Copyright 2021 Craig Edwards and D++ contributors
 * (https://github.com/brainboxdotcc/DPP/graphs/contributors)
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 * http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 *
 ************************************************************************************/

#include <string_view>
#include <iostream>
#include <fstream>
#include <dpp/exception.h>
#include <dpp/isa_detection.h>
#include <dpp/discordvoiceclient.h>
#include <opus/opus.h>
#include "../../dave/encryptor.h"
#include "enabled.h"

namespace dpp {

namespace {

/* Discord may send the voice endpoint as "host", "host:port" or with a scheme, path and/or query, e.g. "wss://host/path?x=y" */
std::string endpoint_strip_scheme(const std::string &endpoint) {
	const size_t scheme = endpoint.find("://");
	return scheme == std::string::npos ? endpoint : endpoint.substr(scheme + 3);
}

std::string endpoint_authority(const std::string &endpoint) {
	const std::string rest = endpoint_strip_scheme(endpoint);
	return rest.substr(0, rest.find_first_of("/?"));
}

std::string endpoint_urlpath(const std::string &endpoint, int version) {
	const std::string rest = endpoint_strip_scheme(endpoint);
	const size_t start = rest.find_first_of("/?");
	std::string path = start == std::string::npos ? "/" : rest.substr(start);
	if (path[0] != '/') {
		path = "/" + path;
	}
	const char sep = path.find('?') == std::string::npos ? '?' : (path.back() == '?' || path.back() == '&' ? '\0' : '&');
	return path + (sep ? std::string(1, sep) : std::string()) + "v=" + std::to_string(version);
}

std::string endpoint_host(const std::string &endpoint) {
	const std::string authority = endpoint_authority(endpoint);
	return authority.substr(0, authority.find(':'));
}

std::string endpoint_port(const std::string &endpoint) {
	const std::string authority = endpoint_authority(endpoint);
	const size_t colon = authority.find(':');
	const std::string port = colon == std::string::npos ? "" : authority.substr(colon + 1);
	return port.empty() || port.find_first_not_of("0123456789") != std::string::npos ? "443" : port;
}

}

discord_voice_client::discord_voice_client(dpp::cluster* _cluster, full_reconnection_callback_t _reconnection_callback, snowflake _channel_id, snowflake _server_id, const std::string &_token, const std::string &_session_id, const std::string &_host, bool enable_dave)
	: websocket_client(_cluster, endpoint_host(_host), endpoint_port(_host), endpoint_urlpath(_host, voice_protocol_version), OP_TEXT),
	connect_time(0),
	mixer(std::make_unique<audio_mixer>()),
	port(0),
	ssrc(0),
	timescale(1000000),
	paused(false),
	sent_stop_frames(false),
	last_loop_time(time(nullptr)),
	encoder(nullptr),
	repacketizer(nullptr),
	fd(INVALID_SOCKET),
	sequence(0),
	receive_sequence(-1),
	timestamp(0),
	packet_nonce(1),
	last_timestamp(std::chrono::high_resolution_clock::now()),
	sending(false),
	tracks(0),
	dave_version(enable_dave ? dave_version_1 : dave_version_none),
	creator(_cluster),
	reconnection_callback(std::move(_reconnection_callback)),
	terminating(false),
	heartbeat_interval(0),
	last_heartbeat(time(nullptr)),
	token(_token),
	sessionid(_session_id),
	server_id(_server_id),
	channel_id(_channel_id)
{
	setup();
}

void discord_voice_client::setup()
{
	int opusError = 0;
	encoder = opus_encoder_create(opus_sample_rate_hz, opus_channel_count, OPUS_APPLICATION_VOIP, &opusError);
	if (opusError) {
		throw dpp::voice_exception(err_opus, "discord_voice_client::discord_voice_client; opus_encoder_create() failed");
	}
	repacketizer = opus_repacketizer_create();
	if (!repacketizer) {
		throw dpp::voice_exception(err_opus, "discord_voice_client::discord_voice_client; opus_repacketizer_create() failed");
	}
	try {
		this->connect();
	}
	catch (...) {
		cleanup();
		throw;
	}
}

}
