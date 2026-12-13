#include "stdafx.h"

// Love / hate feedback for the playing track, sent to the ListenBrainz
// recording-feedback endpoint: score 1 = love, -1 = hate, 0 = remove.
namespace lbz
{
	namespace
	{
		std::string get_feedback_url()
		{
			std::string url = get_api_url();
			static const std::string suffix = "/submit-listens";
			if (url.size() >= suffix.size() && url.compare(url.size() - suffix.size(), suffix.size(), suffix) == 0)
			{
				url.erase(url.size() - suffix.size());
			}
			while (!url.empty() && url.back() == '/') url.pop_back();
			return url + "/feedback/recording-feedback";
		}

		const char* score_name(int score)
		{
			switch (score)
			{
			case 1: return "Loved";
			case -1: return "Hated";
			default: return "Removed love/hate for";
			}
		}

		// Console line plus a popup, so a failure is noticed without watching the console.
		void warn(const char* msg)
		{
			spam(msg);
			std::string copy = msg;
			fb2k::inMainThread([copy]()
				{
					popup_message::g_show(copy.c_str(), PFC_string_formatter() << component_name << " - love/hate not sent");
				});
		}

		void send_feedback(int score)
		{
			metadb_handle_ptr handle;
			if (!playback_control::get()->get_now_playing(handle))
			{
				warn("Nothing is playing.");
				return;
			}

			const file_info_impl info = handle->get_info_ref()->info();
			const char* mbid = info.meta_get("MUSICBRAINZ_TRACKID", 0);
			if (!is_uuid(mbid)) mbid = info.meta_get("MUSICBRAINZ TRACK ID", 0);
			if (!is_uuid(mbid))
			{
				warn(PFC_string_formatter() << "The playing track has no MUSICBRAINZ_TRACKID (recording MBID) tag, so it can't be sent to ListenBrainz.");

" << info.meta_get("title", 0 ) );
				return;
			}

			const char* title = info.meta_get("title", 0);
			std::string label = title ? title : mbid;

			json j;
			j["recording_mbid"] = mbid;
			j["score"] = score;

			std::string body = j.dump();
			std::string url = get_feedback_url();
			std::string token = prefs::str_user_token.get_ptr();

			std::thread([body, url, token, score, label]()
				{
					pfc::string8_fast buffer;
					try
					{
						http_request_post_v2::ptr request;
						http_client::get()->create_request("POST")->cast(request);
						request->add_header("Authorization", PFC_string_formatter() << "Token " << token.c_str());
						request->set_post_data(body.c_str(), body.length(), "application/json");
						auto response = request->run_ex(url.c_str(), fb2k::noAbort);
						response->read_string_raw(buffer, fb2k::noAbort);

						json r = json::parse(buffer.get_ptr(), nullptr, false);
						if (r.is_object() && r["status"].is_string() && r["status"].get_ref<const std::string&>() == "ok")
						{
							spam(PFC_string_formatter() << score_name(score) << ": " << label.c_str());
							return;
						}
						if (r.is_object() && r["error"].is_string())
						{
							buffer = r["error"].get_ref<const std::string&>().c_str();
						}
					}
					catch (const std::exception& e)
					{
						buffer = e.what();
					}
					warn(PFC_string_formatter() << "ListenBrainz did not accept the love/hate: " << buffer);
				}).detach();
		}

		bool shift_down()
		{
			return (GetKeyState(VK_SHIFT) & 0x8000) != 0;
		}
	}

	class lbz_feedback_commands : public mainmenu_commands
	{
	public:
		enum { cmd_love, cmd_hate, cmd_remove, cmd_count };

		t_uint32 get_command_count() override { return cmd_count; }

		GUID get_command(t_uint32 index) override
		{
			switch (index)
			{
			case cmd_love: return guids::mainmenu_love;
			case cmd_hate: return guids::mainmenu_hate;
			case cmd_remove: return guids::mainmenu_remove_feedback;
			default: uBugCheck();
			}
		}

		GUID get_parent() override { return mainmenu_groups::playback; }

		void get_name(t_uint32 index, pfc::string_base& out) override
		{
			switch (index)
			{
			case cmd_love: out = "ListenBrainz: Love playing track"; break;
			case cmd_hate: out = "ListenBrainz: Hate playing track"; break;
			default: out = "ListenBrainz: Remove love/hate of playing track"; break;
			}
		}

		bool get_description(t_uint32 index, pfc::string_base& out) override
		{
			switch (index)
			{
			case cmd_love: out = "Love the playing track on ListenBrainz. Hold Shift to remove the love."; break;
			case cmd_hate: out = "Hate the playing track on ListenBrainz. Hold Shift to remove the hate."; break;
			default: out = "Remove love/hate of the playing track on ListenBrainz."; break;
			}
			return true;
		}

		bool get_display(t_uint32 index, pfc::string_base& out, t_uint32& flags) override
		{
			flags = 0;
			get_name(index, out);
			if (!is_valid_token() || !playback_control::get()->is_playing()) flags |= flag_disabled;
			return true;
		}

		void execute(t_uint32 index, service_ptr_t<service_base> callback) override
		{
			if (!is_valid_token())
			{
				warn("Set a valid ListenBrainz token in the preferences first.");
				return;
			}
			int score = 0;
			if (index == cmd_love) score = shift_down() ? 0 : 1;
			else if (index == cmd_hate) score = shift_down() ? 0 : -1;
			send_feedback(score);
		}
	};

	FB2K_SERVICE_FACTORY(lbz_feedback_commands);
}
