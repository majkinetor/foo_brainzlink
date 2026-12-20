#include "stdafx.h"
#include "http_task.h"
#include "ufid.h"

#include <thread>

namespace lbz
{
	int feedback_score(const file_info& info);
	struct mbid
	{
		std::string primary, secondary, name;
	};

	static const std::vector<mbid> mbids =
	{
		{ "MUSICBRAINZ_ARTISTID", "MUSICBRAINZ ARTIST ID", "artist_mbids" },
		{ "MUSICBRAINZ_ALBUMID", "MUSICBRAINZ ALBUM ID", "release_mbid" },
		{ "MUSICBRAINZ_RELEASEGROUPID", "MUSICBRAINZ RELEASE GROUP ID", "release_group_mbid" },
		{ "MUSICBRAINZ_RELEASETRACKID", "MUSICBRAINZ RELEASE TRACK ID", "track_mbid" },
		{ "MUSICBRAINZ_TRACKID", "MUSICBRAINZ TRACK ID", "recording_mbid" },
		{ "MUSICBRAINZ_WORKID", "MUSICBRAINZ WORK ID", "work_mbids"},
	};

	static const std::vector<std::string> standard_tags =
	{
		"album artist",
		"date",
		"discnumber",
		"isrc",
		"totaldiscs",
		"totaltracks",
		"tracknumber",
	};

	class lbz_play_callback_static : public play_callback_static
	{
	public:
		uint32_t get_flags() override
		{
			return flag_on_playback_starting | flag_on_playback_new_track | flag_on_playback_time | flag_on_playback_dynamic_info | flag_on_playback_dynamic_info_track;
		}

		void on_playback_new_track(metadb_handle_ptr handle) override
		{
			ufid::learn(handle);
			// A track the user picked to play is never skipped.
			const bool picked = m_command == playback_control::track_command_settrack;
			m_command = playback_control::track_command_default;
			if (!picked && prefs::check_skip_hated.get_value() && feedback_score(handle->get_info_ref()->info()) < 0)
			{
				// Stop after many hated tracks in a row, so a hated playlist can't loop forever.
				if (++m_hated_skips <= 50)
				{
					FB2K_console_formatter() << component_name << ": skipping hated track " << handle->get_path();
					fb2k::inMainThread([] { playback_control::get()->next(); });
					return;
				}
			}
			else m_hated_skips = 0;
			m_counter = 0;
			m_submitted = false;
			m_song = {};
			m_between = false;
			m_skipped.clear();
			const double length = handle->get_length();
			// A stream has no length: its songs come from the station's title updates.
			m_radio = length <= 0.0 && prefs::check_enabled.get_value() && prefs::check_radio.get_value();
			m_station.clear();
			m_station_dumped = false;
			if (m_radio) m_station = station_of(handle->get_info_ref()->info(), true);
			if (length >= 5.0 && prefs::check_enabled.get_value())
			{
				const size_t half = static_cast<size_t>(std::round(length / 2));
				m_target = std::min<size_t>(half, 240U);
				m_listened_at = pfc::fileTimeWtoU(pfc::fileTimeNow());
			}
			else
			{
				m_target = SIZE_MAX;
				m_listened_at = 0;
			}
		}

		void on_playback_time(double) override
		{
			if (m_radio)
			{
				// Between songs (a jingle, an ad), the song's time stops.
				if (m_song.artist.empty() || m_between) return;
				m_song.counter++;
				if (!m_song.now_sent && m_song.counter >= 2)
				{
					m_song.now_sent = true;
					submit_radio(listen_type::playing_now);
				}
				// At or past: the setting may have been lowered while the song plays.
				else if (!m_song.submitted && m_song.counter >= radio_seconds())
				{
					m_song.submitted = true;
					submit_radio(listen_type::single);
				}
				return;
			}

			if (m_target == SIZE_MAX) return;

			m_counter++;

			if (m_counter == 2)
			{
				submit(listen_type::playing_now);
			}
			else if (!m_submitted && m_counter >= m_target)
			{
				m_submitted = true;
				submit(listen_type::single);
			}
		}

		void on_playback_dynamic_info(const file_info& info) override
		{
			if (m_radio && m_station.empty()) m_station = station_of(info, false);
		}
		void on_playback_dynamic_info_track(const file_info& info) override
		{
			if (!m_radio) return;
			if (m_station.empty()) m_station = station_of(info, false);
			if (m_station.empty() && !m_station_dumped)
			{
				// Where the station name lives is not documented: show what the stream gave.
				m_station_dumped = true;
				pfc::string_formatter s;
				s << "Radio: station name not found; stream fields:";
				for (size_t i = 0; i < info.meta_get_count(); ++i) s << " " << info.meta_enum_name(i) << "=" << info.meta_enum_value(i, 0) << ";";
				for (size_t i = 0; i < info.info_get_count(); ++i) s << " " << info.info_enum_name(i) << "=" << info.info_enum_value(i) << ";";
				spam(s);
			}
			radio_song song = parse_radio(info, m_station);
			if (song.artist.empty())
			{
				// Not a song: the current one is kept, so a song that comes back after a jingle goes on
				// instead of being sent again.
				m_between = true;
				const char* t = info.meta_get("title", 0);
				const std::string what = t ? trim(t) : std::string();
				if (what != m_skipped)
				{
					m_skipped = what;
					spam(("Radio: skipped \"" + what + "\": no artist and title" + (prefs::check_radio_split.get_value() ? "" : " (see \"Split title-only songs\" in the preferences)")).c_str());
				}
				return;
			}
			m_between = false;
			m_skipped.clear();
			if (song.artist == m_song.artist && song.title == m_song.title) return;
			song.listened_at = pfc::fileTimeWtoU(pfc::fileTimeNow());
			m_song = song;
		}
		void on_playback_edited(metadb_handle_ptr) override {}
		void on_playback_pause(bool) override {}
		void on_playback_seek(double) override {}
		void on_playback_starting(play_control::t_track_command cmd, bool) override { m_command = cmd; }
		void on_playback_stop(play_control::t_stop_reason) override {}
		void on_volume_change(float) override {}

	private:
		struct radio_song
		{
			std::string artist, title;
			size_t counter = 0;
			uint64_t listened_at = 0;
			bool now_sent = false, submitted = false;
		};

		// Length of the Unicode whitespace (as Python's str.strip() sees it) at s[i], or 0.
		static size_t space_at(const std::string& s, size_t i)
		{
			const auto b = [&](size_t k) { return i + k < s.size() ? (unsigned char)s[i + k] : 0u; };
			const unsigned c = b(0);
			if (c == ' ' || (c >= '\t' && c <= '\r') || (c >= 0x1C && c <= 0x1F)) return 1;
			if (c == 0xC2 && (b(1) == 0x85 || b(1) == 0xA0)) return 2;
			if (c == 0xE1 && b(1) == 0x9A && b(2) == 0x80) return 3;                                    // U+1680
			if (c == 0xE2 && b(1) == 0x80 && (b(2) <= 0x8A || b(2) == 0xA8 || b(2) == 0xA9 || b(2) == 0xAF)) return 3; // U+2000-200A, 2028, 2029, 202F
			if (c == 0xE2 && b(1) == 0x81 && b(2) == 0x9F) return 3;                                    // U+205F
			if (c == 0xE3 && b(1) == 0x80 && b(2) == 0x80) return 3;                                    // U+3000
			return 0;
		}

		static std::string trim(std::string s)
		{
			size_t a = 0, n;
			while (a < s.size() && (n = space_at(s, a)) > 0) a += n;
			size_t e = s.size();
			for (bool more = true; more && e > a;)
			{
				more = false;
				for (size_t len = 1; len <= 3 && len <= e - a; ++len)
					if (space_at(s, e - len) == len) { e -= len; more = true; break; }
			}
			return s.substr(a, e - a);
		}

		// Artist and title of a station's title update; foobar2000 splits Shoutcast/Icecast
		// "Artist - Title" itself. Updates without both (station name, jingles, ads) give an empty song.
		// With the split option, a title-only update (Ogg streams) is split on its first " - ",
		// as foobar2000 does for Shoutcast; never the station name.
		static radio_song parse_radio(const file_info& info, const std::string& station)
		{
			radio_song song;
			const char* artist = info.meta_get("artist", 0);
			const char* title = info.meta_get("title", 0);
			if (artist) song.artist = trim(artist);
			if (title) song.title = trim(title);
			if (song.artist.empty() && !song.title.empty() && song.title != station && prefs::check_radio_split.get_value())
			{
				const size_t dash = song.title.find(" - ");
				if (dash != std::string::npos)
				{
					song.artist = trim(song.title.substr(0, dash));
					song.title = trim(song.title.substr(dash + 3));
				}
			}
			if (song.artist.empty() || song.title.empty()) return {};
			return song;
		}

		// The station name of a stream. A stream's static info or its playlist entry give it as the
		// title before any song plays (with_title), Shoutcast/Icecast as icy-name.
		static std::string station_of(const file_info& info, bool with_title)
		{
			for (const char* name : { "icy-name", "icy_name", "station" })
			{
				const char* v = info.meta_get(name, 0);
				if (v && *v) return trim(v);
				v = info.info_get(name);
				if (v && *v) return trim(v);
			}
			if (with_title && !info.meta_exists("artist"))
			{
				const char* v = info.meta_get("title", 0);
				if (v && *v) return trim(v);
			}
			return {};
		}

		// ListenBrainz takes at most 50 tags of at most 64 characters each.
		static void add_tag(json& tags, std::string t)
		{
			t = trim(t);
			// 64 characters, not bytes: never cut a UTF-8 character in two.
			size_t chars = 0, i = 0;
			for (; i < t.size(); ++i)
				if (((unsigned char)t[i] & 0xC0) != 0x80 && ++chars > 64) break;
			t.resize(i);
			if (t.empty() || tags.size() >= 50) return;
			for (const auto& x : tags) if (x.get<std::string>() == t) return;
			tags.push_back(t);
		}

		static std::vector<std::string> split_commas(const std::string& all)
		{
			std::vector<std::string> out;
			size_t start = 0;
			while (start <= all.size())
			{
				size_t end = all.find_first_of(",;", start);
				if (end == std::string::npos) end = all.size();
				out.push_back(trim(all.substr(start, end - start)));
				start = end + 1;
			}
			return out;
		}

		static json radio_tags()
		{
			json tags = json::array();
			for (const auto& t : split_commas(prefs::str_radio_tags.get_ptr())) add_tag(tags, t);
			return tags;
		}

		// Every value of the file tags named in the preferences (GENRE by default).
		static json file_tags(const file_info& info)
		{
			json tags = json::array();
			if (!prefs::check_file_tags.get_value()) return tags;
			for (const auto& field : split_commas(prefs::str_file_tags.get_ptr()))
			{
				if (field.empty()) continue;
				const size_t idx = info.meta_find(field.c_str());
				if (idx == SIZE_MAX) continue;
				const std::string seps = prefs::str_tag_separators.get_ptr();
				for (size_t i = 0; i < info.meta_enum_value_count(idx); ++i)
				{
					// A value such as "Rock; Pop" is split on each character of the separators setting.
					const std::string v = info.meta_enum_value(idx, i);
					size_t start = 0;
					while (start <= v.size())
					{
						size_t end = seps.empty() ? std::string::npos : v.find_first_of(seps, start);
						if (end == std::string::npos) end = v.size();
						add_tag(tags, v.substr(start, end - start));
						start = end + 1;
					}
				}
			}
			return tags;
		}

		static size_t radio_seconds()
		{
			const t_int64 s = prefs::int_radio_seconds.get_value();
			return s < 5 ? 5 : static_cast<size_t>(s);
		}

		void submit_radio(listen_type type)
		{
			metadb_handle_ptr handle;
			if (!playback_control::get()->get_now_playing(handle)) return;
			if (!check_preferences(handle, type, true)) return;

			json track_metadata = json::object();
			track_metadata["artist_name"] = m_song.artist;
			track_metadata["track_name"] = m_song.title;
			json additional_info = json::object();
			const char* path = handle->get_path();
			if (path && (strncmp(path, "http://", 7) == 0 || strncmp(path, "https://", 8) == 0)) additional_info["origin_url"] = path;
			if (!m_station.empty()) additional_info["music_service_name"] = m_station;
			json tags = radio_tags();
			if (!tags.empty()) additional_info["tags"] = tags;
			add_client_details(additional_info);
			track_metadata["additional_info"] = additional_info;

			json j = json::object();
			j["listen_type"] = type == listen_type::single ? "single" : "playing_now";
			j["payload"] = json::array();
			if (type == listen_type::single) j["payload"][0]["listened_at"] = m_song.listened_at;
			j["payload"][0]["track_metadata"] = track_metadata;
			if (type == listen_type::single) spam(PFC_string_formatter() << "Radio: submitting " << m_song.artist.c_str() << " - " << m_song.title.c_str());

			std::thread([=]() { http_task(type, j).run(); }).detach();
		}

		static void add_client_details(json& additional_info)
		{
			if (!prefs::check_client_details.get_value()) return;
			additional_info["media_player"] = "foobar2000";
			additional_info["media_player_version"] = core_version_info_v2::get()->get_version_as_text();
			additional_info["submission_client"] = component_name;
			additional_info["submission_client_version"] = component_version;
		}

		// radio: a stream is never in the Media Library, so that check is left out for it.
		bool check_preferences(const metadb_handle_ptr& handle, listen_type type, bool radio = false)
		{
			const bool report = type == listen_type::single;

			if (!prefs::check_enabled.get_value()) return false;

			if (!is_valid_token())
			{
				if (report) spam("Token not set. Not submitting.");
				return false;
			}

			if (!radio && prefs::check_library.get_value() && !library_manager::get()->is_item_in_library(handle))
			{
				if (report) spam("Track not in Media Library. Not submitting.");
				return false;
			}

			if (prefs::check_skip.get_value() && !prefs::str_query.is_empty())
			{
				search_filter_v2::ptr filter;

				try
				{
					filter = search_filter_manager_v2::get()->create_ex(prefs::str_query.get_ptr(), fb2k::service_new<completion_notify_dummy>(), search_filter_manager_v2::KFlagSuppressNotify);
				}
				catch (...) {}

				if (filter.is_valid())
				{
					metadb_handle_list items = pfc::list_single_ref_t<metadb_handle_ptr>(handle);

					pfc::array_t<bool> mask;
					mask.set_size(items.get_count());
					filter->test_multi(items, mask.get_ptr());
					items.filter_mask(mask.get_ptr());

					if (items.get_count() == 1)
					{
						if (report) spam("Track matches skip query. Not submitting.");
						return false;
					}
				}
			}

			return true;
		}

		json get_additional_info(const file_info& info)
		{
			json additional_info = json::object();

			for (const std::string& name : standard_tags)
			{
				std::string value = get_tag(info, name);
				if (!value.empty())
				{
					if (name == "album artist")
					{
						additional_info["albumartist"] = value;
					}
					else if (name == "discnumber" || name == "totaldiscs" || name == "totaltracks" || name == "tracknumber")
					{
						try {
							additional_info[name] = stoi(value);
						}
						catch (const std::exception&) { // not a number, or too big for one
							additional_info[name] = value;
						}
					}
					else
					{
						additional_info[name] = value;
					}
				}
			}

			for (const auto& [primary, secondary, name] : mbids)
			{
				if (name == "artist_mbids" || name == "work_mbids")
				{
					size_t idx = info.meta_find(primary.c_str());
					if (idx == SIZE_MAX) idx = info.meta_find(secondary.c_str());
					if (idx != SIZE_MAX)
					{
						const size_t count = info.meta_enum_value_count(idx);
						std::vector<std::string> values;
						for (size_t i = 0; i < count; ++i)
						{
							const char* value = info.meta_enum_value(idx, i);
							if (is_uuid(value))
							{
								values.emplace_back(value);
							}
						}
						if (values.size() > 0)
						{
							additional_info[name] = values;
						}
					}
				}
				else
				{
					const char* value = info.meta_get(primary.c_str(), 0);
					if (!is_uuid(value)) value = info.meta_get(secondary.c_str(), 0);
					if (!is_uuid(value) && name == "recording_mbid") value = ufid::recording_for(info);
					if (is_uuid(value))
					{
						additional_info[name] = value;
					}
				}
			}

			json tags = file_tags(info);
			if (!tags.empty()) additional_info["tags"] = tags;

			const double length = info.get_length();
			if (length > 0.0)
			{
				additional_info["duration_ms"] = (unsigned long)round(length * 1000);
			}

			add_client_details(additional_info);

			return additional_info;
		}

		std::string get_tag(const file_info& info, const std::string& name)
		{
			if (name == "artist" && !prefs::check_artist_first.get_value())
			{
				if (m_obj.is_empty())
				{
					titleformat_compiler::get()->compile_force(m_obj, "[%artist%]");
				}
				pfc::string8 artist;
				playback_control::get()->playback_format_title(nullptr, artist, m_obj, nullptr, playback_control::display_level_all);
				return artist.get_ptr();
			}
			else
			{
				const char* value = info.meta_get(name.c_str(), 0);
				if (value == nullptr) return std::string();
				return value;
			}
		}

		void submit(listen_type type)
		{
			metadb_handle_ptr handle;
			if (!playback_control::get()->get_now_playing(handle)) return;
			const file_info_impl info = handle->get_info_ref()->info();

			std::string artist = get_tag(info, "artist");
			std::string title = get_tag(info, "title");
			if (artist.empty() || title.empty()) return;

			if (!check_preferences(handle, type)) return;

			json j = json::object();
			j["payload"] = json::array();
			json track_metadata = json::object();

			track_metadata["artist_name"] = artist;
			track_metadata["track_name"] = title;

			if (type == listen_type::playing_now)
			{
				j["listen_type"] = "playing_now";
			}
			else if (type == listen_type::single)
			{
				j["listen_type"] = "single";
				// Set listening time to start of playback
				j["payload"][0]["listened_at"] = m_listened_at;
			}

			const char* album = info.meta_get("album", 0);
			if (album != nullptr)
			{
				track_metadata["release_name"] = album;
			}
			track_metadata["additional_info"] = get_additional_info(info);
			j["payload"][0]["track_metadata"] = track_metadata;

			auto t = std::thread([=]()
				{
					http_task task(type, j);
					task.run();
				});

			t.detach();
		}

		size_t m_counter = 0;
		size_t m_target = SIZE_MAX;
		uint64_t m_listened_at = 0;
		titleformat_object::ptr m_obj;
		bool m_radio = false;
		play_control::t_track_command m_command = playback_control::track_command_default;
		size_t m_hated_skips = 0;
		bool m_submitted = false;   // the track's listen is sent
		radio_song m_song;
		bool m_between = false;     // the station plays no song now
		std::string m_skipped;      // the last title-only update logged
		std::string m_station;
		bool m_station_dumped = false;
	};

	FB2K_SERVICE_FACTORY(lbz_play_callback_static);
}
