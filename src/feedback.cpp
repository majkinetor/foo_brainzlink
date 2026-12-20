#include "stdafx.h"
#include "foobar2000/SDK/coreDarkMode.h"
#include "ufid.h"
#include <algorithm>
#include <atomic>
#include <set>
#include <string>
#include <thread>
#include <unordered_map>

// Love / hate feedback, sent to the ListenBrainz recording-feedback endpoint:
// score 1 = love, -1 = hate, 0 = remove.
// Feedback is also kept locally (per recording MBID) and exposed as the
// %lb_feedback% title formatting field. It can be synced from ListenBrainz.
namespace lbz
{
	namespace
	{
		static constexpr GUID mainmenu_group = { 0x3c7be2a1, 0x5d09, 0x4f6e, { 0x8b, 0x14, 0xc2, 0x9a, 0x6f, 0x30, 0xe7, 0x58 } };
		static constexpr GUID context_group = { 0x5ad3e7c0, 0x18f4, 0x4b92, { 0xa7, 0x6d, 0xe1, 0x3c, 0x08, 0x5b, 0xf2, 0x9a } };

		// ---- local store ----------------------------------------------------

		class feedback_store : public cfg_var
		{
		public:
			feedback_store(const GUID& guid) : cfg_var(guid) {}

			int get(const char* mbid)
			{
				PFC_INSYNC_READ(m_lock);
				auto it = m_map.find(mbid);
				return it == m_map.end() ? 0 : it->second;
			}

			void set(const std::string& mbid, int score)
			{
				PFC_INSYNC_WRITE(m_lock);
				if (score == 0) m_map.erase(mbid);
				else m_map[mbid] = score;
			}

			void replace(std::unordered_map<std::string, int>&& map)
			{
				PFC_INSYNC_WRITE(m_lock);
				m_map = std::move(map);
			}

		private:
			void get_data_raw(stream_writer* stream, abort_callback& abort) override
			{
				json j = json::object();
				{
					PFC_INSYNC_READ(m_lock);
					for (const auto& kv : m_map) j[kv.first] = kv.second;
				}
				stream->write_string(j.dump(), abort);
			}

			void set_data_raw(stream_reader* stream, t_size, abort_callback& abort) override
			{
				json j = json::parse(stream->read_string(abort).get_ptr(), nullptr, false);
				if (!j.is_object()) return;
				PFC_INSYNC_WRITE(m_lock);
				m_map.clear();
				for (auto it = j.begin(); it != j.end(); ++it)
				{
					if (it.value().is_number_integer()) m_map[it.key()] = it.value().get<int>();
				}
			}

			std::unordered_map<std::string, int> m_map;
			pfc::readWriteLock m_lock;
		};

		feedback_store store(guids::feedback_store);

		// ---- helpers --------------------------------------------------------

		const char* get_mbid(const file_info& info)
		{
			const char* mbid = info.meta_get("MUSICBRAINZ_TRACKID", 0);
			if (!is_uuid(mbid)) mbid = info.meta_get("MUSICBRAINZ TRACK ID", 0);
			return is_uuid(mbid) ? mbid : ufid::recording_for(info);
		}

		// ---- file tag ---------------------------------------------------------

		std::string tag_name()
		{
			std::string t = prefs::str_feedback_tag.get_ptr();
			return t.empty() ? std::string(prefs::defaults::str_feedback_tag) : t;
		}

		int tag_score(const file_info& info, const std::string& tag)
		{
			const char* v = info.meta_get(tag.c_str(), 0);
			if (!v) return 0;
			int n = atoi(v);
			return n > 0 ? 1 : n < 0 ? -1 : 0;
		}

		// Local store first; with the tag option on, fall back to the file tag.
		int get_score(const file_info& info)
		{
			const char* mbid = get_mbid(info);
			int score = mbid ? store.get(mbid) : 0;
			if (score == 0 && prefs::check_feedback_tag.get_value()) score = tag_score(info, tag_name());
			return score;
		}

		// Whether the file tag differs from the stored score.
		bool tag_differs(const file_info& info, const std::string& tag)
		{
			const char* mbid = get_mbid(info);
			if (!mbid) return false;
			int want = store.get(mbid);
			if (want == 0) return info.meta_get(tag.c_str(), 0) != nullptr;
			const char* v = info.meta_get(tag.c_str(), 0);
			return !v || strcmp(v, want > 0 ? "1" : "-1") != 0;
		}

		// Writes the stored score of each track (by MBID) to the tag; removes the tag when there is none.
		class tag_filter : public file_info_filter
		{
		public:
			tag_filter(const std::string& tag) : m_tag(tag) {}

			bool apply_filter(trackRef, t_filestats, file_info& info) override
			{
				if (!tag_differs(info, m_tag)) return false;
				int want = store.get(get_mbid(info));
				if (want == 0) info.meta_remove_field(m_tag.c_str());
				else info.meta_set(m_tag.c_str(), want > 0 ? "1" : "-1");
				return true;
			}

		private:
			std::string m_tag;
		};

		// Main thread only. Files that can't be written are reported by foobar2000.
		void write_tags(const metadb_handle_list& all)
		{
			// Playlists can hold entries whose file was moved or deleted (same MBID as a track that
			// still exists): leave them out rather than report "Object not found" for them.
			metadb_handle_list items;
			for (size_t i = 0; i < all.get_count(); ++i)
			{
				try
				{
					if (filesystem::g_exists(all[i]->get_path(), fb2k::noAbort)) items.add_item(all[i]);
				}
				catch (...) {}
			}
			if (items.get_count() == 0) return;
			metadb_io_v2::get()->update_info_async(items, fb2k::service_new<tag_filter>(tag_name()), core_api::get_main_window(), metadb_io_v2::op_flag_delay_ui, nullptr);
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

		void popup(const std::string& msg, const char* title)
		{
			std::string t = std::string(component_name) + " - " + title;
			fb2k::inMainThread([msg, t]()
				{
					popup_message::g_show(msg.c_str(), t.c_str());
				});
		}

		// Console line plus a popup, so a failure is noticed without watching the console.
		void warn(const char* msg)
		{
			spam(msg);
			popup(msg, "love/hate not sent");
		}

		// Read the whole response; throws on network errors.
		std::string http(const char* method, const std::string& url, const std::string& token, const std::string* body)
		{
			pfc::string8_fast buffer;
			http_request::ptr request = http_client::get()->create_request(method);
			request->add_header("Authorization", PFC_string_formatter() << "Token " << token.c_str());
			if (body)
			{
				http_request_post_v2::ptr post;
				request->cast(post);
				post->set_post_data(body->c_str(), body->length(), "application/json");
			}
			auto response = request->run_ex(url.c_str(), fb2k::noAbort);
			response->read_string_raw(buffer, fb2k::noAbort);
			return buffer.get_ptr();
		}

		// Library, all playlists and the playing track. Main thread only.
		metadb_handle_list known_items()
		{
			metadb_handle_list all;
			library_manager::get()->get_all_items(all);
			auto pm = playlist_manager::get();
			for (size_t i = 0, n = pm->get_playlist_count(); i < n; ++i)
			{
				metadb_handle_list items;
				pm->playlist_get_all_items(i, items);
				all.add_items(items);
			}
			metadb_handle_ptr playing;
			if (playback_control::get()->get_now_playing(playing)) all.add_item(playing);
			all.sort_by_pointer_remove_duplicates();
			return all;
		}

		metadb_handle_list with_mbids(const metadb_handle_list& all, const std::set<std::string>& mbids)
		{
			metadb_handle_list out;
			for (size_t i = 0; i < all.get_count(); ++i)
			{
				const char* mbid = get_mbid(all[i]->get_info_ref()->info());
				if (mbid && mbids.count(mbid)) out.add_item(all[i]);
			}
			return out;
		}

		// Tell everything showing %lb_feedback% to redraw. Main thread only.
		void refresh_all()
		{
			metadb_handle_list all = known_items();
			if (all.get_count()) metadb_io::get()->dispatch_refresh(all);
		}

		// After a successful send: redraw, and save in the file tag if enabled. Main thread only.
		void on_sent(const std::set<std::string>& changed)
		{
			metadb_handle_list items = with_mbids(known_items(), changed);
			if (items.get_count() == 0) return;
			metadb_io::get()->dispatch_refresh(items);
			if (prefs::check_feedback_tag.get_value()) write_tags(items);
		}

		// ---- sending --------------------------------------------------------

		void send_feedback(metadb_handle_list_cref items, int score)
		{
			if (!is_valid_token())
			{
				warn("Set a valid ListenBrainz token in the preferences first.");
				return;
			}
			if (items.get_count() == 0)
			{
				warn("No track to love/hate: nothing is playing or selected.");
				return;
			}

			std::vector<std::pair<std::string, std::string>> work; // mbid, label
			std::set<std::string> seen;
			std::vector<int> current;
			size_t no_mbid = 0;
			for (size_t i = 0; i < items.get_count(); ++i)
			{
				ufid::learn(items[i]);
				const file_info& info = items[i]->get_info_ref()->info();
				const char* mbid = get_mbid(info);
				if (!mbid) { ++no_mbid; continue; }
				if (!seen.insert(mbid).second) continue;
				const char* title = info.meta_get("title", 0);
				work.emplace_back(mbid, title ? title : mbid);
				current.push_back(get_score(info));
			}

			if (work.empty())
			{
				warn(items.get_count() == 1
					? "The track has no MUSICBRAINZ_TRACKID (recording MBID) tag, so it can't be sent to ListenBrainz."
					: "None of the selected tracks has a MUSICBRAINZ_TRACKID (recording MBID) tag, so nothing was sent to ListenBrainz.");
				return;
			}

			// Toggle: loving tracks that are all loved already removes the love (same for hate).
			if (score != 0 && std::all_of(current.begin(), current.end(), [score](int c) { return c == score; }))
			{
				score = 0;
			}

			std::string url = get_api_root() + "/feedback/recording-feedback";
			std::string token = prefs::str_user_token.get_ptr();

			std::thread([work, url, token, score, no_mbid]()
				{
					auto changed = std::make_shared<std::set<std::string>>();
					std::string errors;
					for (const auto& [mbid, label] : work)
					{
						std::string error;
						try
						{
							json j;
							j["recording_mbid"] = mbid;
							j["score"] = score;
							std::string body = j.dump();
							json r = json::parse(http("POST", url, token, &body), nullptr, false);
							if (r.is_object() && r["status"].is_string() && r["status"].get_ref<const std::string&>() == "ok")
							{
								store.set(mbid, score);
								changed->insert(mbid);
								spam(PFC_string_formatter() << score_name(score) << ": " << label.c_str());
								continue;
							}
							error = r.is_object() && r["error"].is_string() ? r["error"].get<std::string>() : r.dump();
						}
						catch (const std::exception& e)
						{
							error = e.what();
						}
						spam(PFC_string_formatter() << "Not sent: " << label.c_str() << ": " << error.c_str());
						errors += label + ": " + error + "\n";
					}

					if (!changed->empty())
					{
						fb2k::inMainThread([changed]() { on_sent(*changed); });
					}
					if (!errors.empty() || no_mbid)
					{
						std::string msg;
						if (!errors.empty()) msg += "ListenBrainz did not accept the love/hate for:\n" + errors;
						if (no_mbid) msg += (msg.empty() ? "" : "\n") + std::to_string(no_mbid) + " track(s) skipped: no MUSICBRAINZ_TRACKID tag.";
						popup(msg, "love/hate not sent");
					}
				}).detach();
		}

		// ---- sync -----------------------------------------------------------

		std::atomic<bool> syncing{ false };
		std::atomic<bool> synced{ false }; // a sync succeeded this session

		void sync_feedback(bool interactive)
		{
			if (!is_valid_token())
			{
				if (interactive) popup("Set a valid ListenBrainz token in the preferences first.", "sync failed");
				return;
			}
			if (syncing.exchange(true))
			{
				if (interactive) popup("A sync is already running.", "sync");
				return;
			}

			std::string base = get_api_root();
			std::string token = prefs::str_user_token.get_ptr();

			std::thread([base, token, interactive]()
				{
					std::string error;
					try
					{
						json v = json::parse(http("GET", base + "/validate-token", token, nullptr), nullptr, false);
						if (!v.is_object() || !v["valid"].is_boolean() || !v["valid"].get<bool>() || !v["user_name"].is_string())
						{
							throw std::runtime_error("the token was not accepted");
						}
						std::string user = v["user_name"].get<std::string>();

						std::unordered_map<std::string, int> map;
						const int count = 1000;
						for (int offset = 0;; offset += count)
						{
							pfc::string8 enc;
							pfc::urlEncode(enc, user.c_str());
							std::string url = base + "/feedback/user/" + enc.get_ptr() + "/get-feedback?count=" + std::to_string(count) + "&offset=" + std::to_string(offset);
							json r = json::parse(http("GET", url, token, nullptr), nullptr, false);
							if (!r.is_object() || !r["feedback"].is_array())
							{
								throw std::runtime_error(r.is_object() && r["error"].is_string() ? r["error"].get<std::string>() : "unexpected response");
							}
							for (auto& f : r["feedback"])
							{
								if (f["recording_mbid"].is_string() && f["score"].is_number_integer() && f["score"].get<int>() != 0)
								{
									map[f["recording_mbid"].get<std::string>()] = f["score"].get<int>();
								}
							}
							if (r["feedback"].size() < static_cast<size_t>(count)) break;
						}

						size_t total = map.size(), loved = 0;
						for (const auto& kv : map) if (kv.second > 0) ++loved;
						store.replace(std::move(map));
						synced = true;
						spam(PFC_string_formatter() << "Synced " << total << " love/hate(s) from ListenBrainz for " << user.c_str());
						fb2k::inMainThread([interactive, user, loved, hated = total - loved]()
							{
								refresh_all();
								if (!interactive) return;
								metadb_handle_list all;
								library_manager::get()->get_all_items(all);
								size_t lib_loved = 0, lib_hated = 0;
								std::set<std::string> rec_loved, rec_hated;
								for (size_t i = 0; i < all.get_count(); ++i)
								{
									const char* mbid = get_mbid(all[i]->get_info_ref()->info());
									int sc = mbid ? store.get(mbid) : 0;
									if (sc > 0) { ++lib_loved; rec_loved.insert(mbid); } else if (sc < 0) { ++lib_hated; rec_hated.insert(mbid); }
								}
								popup("Synced from ListenBrainz for " + user + ":\n\n"
									+ std::to_string(loved) + " loved, " + std::to_string(hated) + " hated recording(s).\n"
									+ "In the Media Library: " + std::to_string(lib_loved) + " loved track(s) of " + std::to_string(rec_loved.size()) + " recording(s), "
									+ std::to_string(lib_hated) + " hated track(s) of " + std::to_string(rec_hated.size()) + " recording(s).\n"
									+ "Not in the Media Library: " + std::to_string(loved - rec_loved.size()) + " loved, " + std::to_string(hated - rec_hated.size()) + " hated recording(s).\n\n"
									+ "Tracks are matched by their MUSICBRAINZ_TRACKID tag.", "sync done");
							});
					}
					catch (const std::exception& e)
					{
						error = e.what();
					}
					syncing = false;
					if (!error.empty())
					{
						spam(PFC_string_formatter() << "Love/hate sync failed: " << error.c_str());
						if (interactive) popup("Could not sync loves/hates from ListenBrainz: " + error, "sync failed");
					}
				}).detach();
		}

		FB2K_ON_INIT_STAGE([]()
			{
				if (prefs::check_feedback_sync.get_value() && is_listenbrainz()) sync_feedback(false);
			}, init_stages::after_ui_init);

		// Fill the "ListenBrainz loved" playlist from the library and play it. Main thread only.
		void play_loved()
		{
			metadb_handle_list all, loved;
			library_manager::get()->get_all_items(all);
			for (size_t i = 0; i < all.get_count(); ++i)
			{
				if (get_score(all[i]->get_info_ref()->info()) > 0) loved.add_item(all[i]);
			}
			if (loved.get_count() == 0)
			{
				popup("No loved tracks found in the Media Library. Run Sync loves/hates first, and make sure the files have MUSICBRAINZ_TRACKID tags.", "loved tracks");
				return;
			}
			auto pm = playlist_manager::get();
			static const char* name = "ListenBrainz loved";
			size_t idx = pm->find_playlist(name);
			if (idx == SIZE_MAX) idx = pm->create_playlist(name, SIZE_MAX, SIZE_MAX);
			pm->playlist_clear(idx);
			pm->playlist_add_items(idx, loved, bit_array_false());
			pm->set_active_playlist(idx);
			pm->set_playing_playlist(idx);
			playback_control::get()->start(playback_control::track_command_default);
		}

		// Shows the files whose tag will change (current and new value), like ReplayGain's scan results.
		class tag_update_dialog : public CDialogImpl<tag_update_dialog>
		{
		public:
			enum { IDD = IDD_TAG_UPDATE };

			tag_update_dialog(const metadb_handle_list& items, const std::string& tag) : m_items(items), m_tag(tag) {}

			BEGIN_MSG_MAP_EX(tag_update_dialog)
				MSG_WM_INITDIALOG(OnInitDialog)
				COMMAND_ID_HANDLER_EX(IDOK, OnClose)
				COMMAND_ID_HANDLER_EX(IDCANCEL, OnClose)
			END_MSG_MAP()

		private:
			BOOL OnInitDialog(CWindow, LPARAM)
			{
				m_hooks.AddDialogWithControls(*this);
				std::string summary = std::to_string(m_items.get_count()) + " Media Library file(s) will have the " + m_tag + " tag updated to match your ListenBrainz loves/hates.";
				uSetDlgItemText(*this, IDC_TAG_SUMMARY, summary.c_str());

				CListViewCtrl list(GetDlgItem(IDC_LIST_TAGS));
				list.SetExtendedListViewStyle(LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER);
				CRect rc;
				list.GetClientRect(&rc);
				int w = rc.Width() - GetSystemMetrics(SM_CXVSCROLL);
				list.InsertColumn(0, L"Name", LVCFMT_LEFT, w * 45 / 100);
				list.InsertColumn(1, L"Artist", LVCFMT_LEFT, w * 31 / 100);
				list.InsertColumn(2, L"Current", LVCFMT_LEFT, w * 12 / 100);
				list.InsertColumn(3, L"New", LVCFMT_LEFT, w * 12 / 100);

				for (size_t i = 0; i < m_items.get_count(); ++i)
				{
					const file_info& info = m_items[i]->get_info_ref()->info();
					const char* title = info.meta_get("TITLE", 0);
					pfc::string8 name = title ? pfc::string8(title) : pfc::string8(pfc::string_filename_ext(m_items[i]->get_path()));
					const char* artist = info.meta_get("ARTIST", 0);
					const char* cur = info.meta_get(m_tag.c_str(), 0);
					int want = store.get(get_mbid(info));
					const char* next = want > 0 ? "1" : want < 0 ? "-1" : "(removed)";
					int row = list.InsertItem((int)i, pfc::stringcvt::string_wide_from_utf8(name));
					list.SetItemText(row, 1, pfc::stringcvt::string_wide_from_utf8(artist ? artist : ""));
					list.SetItemText(row, 2, pfc::stringcvt::string_wide_from_utf8(cur ? cur : ""));
					list.SetItemText(row, 3, pfc::stringcvt::string_wide_from_utf8(next));
				}
				GetDlgItem(IDOK).SetFocus();
				return FALSE;
			}

			void OnClose(UINT, int id, CWindow)
			{
				EndDialog(id);
			}

			metadb_handle_list m_items;
			std::string m_tag;
			fb2k::CCoreDarkModeHooks m_hooks;
		};

		// Write the synced loves/hates to the file tags of library tracks, after confirmation. Main thread only.
		void write_all_tags()
		{
			if (!synced)
			{
				popup("Sync loves/hates first, so tags are written from up-to-date data.", "write tags");
				return;
			}
			std::string tag = tag_name();
			metadb_handle_list all, out;
			library_manager::get()->get_all_items(all);
			for (size_t i = 0; i < all.get_count(); ++i)
			{
				if (tag_differs(all[i]->get_info_ref()->info(), tag)) out.add_item(all[i]);
			}
			if (out.get_count() == 0)
			{
				popup("All " + tag + " tags in the Media Library already match your loves/hates.", "write tags");
				return;
			}
			tag_update_dialog dlg(out, tag);
			if (dlg.DoModal(core_api::get_main_window()) == IDOK) write_tags(out);
		}

		bool shift_down()
		{
			return (GetKeyState(VK_SHIFT) & 0x8000) != 0;
		}

		int score_for(int index)
		{
			// index: 0 love, 1 hate, 2 remove; Shift on love/hate removes.
			if (index == 2 || shift_down()) return 0;
			return index == 0 ? 1 : -1;
		}
	}

	// ---- %lb_feedback% --------------------------------------------------------

	class lbz_feedback_field : public metadb_display_field_provider
	{
	public:
		t_uint32 get_field_count() override { return 1; }
		void get_field_name(t_uint32, pfc::string_base& out) override { out = "lb_feedback"; }

		bool process_field(t_uint32, metadb_handle* handle, titleformat_text_out* out) override
		{
			metadb_info_container::ptr info;
			if (!handle->get_info_ref(info)) return false;
			int score = get_score(info->info());
			if (score == 0) return false;
			out->write(titleformat_inputtypes::meta, score > 0 ? "1" : "-1", SIZE_MAX);
			return true;
		}
	};

	FB2K_SERVICE_FACTORY(lbz_feedback_field);

	// ---- main menu (toolbar) --------------------------------------------------

	class lbz_feedback_commands : public mainmenu_commands
	{
	public:
		enum { cmd_love, cmd_hate, cmd_remove, cmd_sync, cmd_play_loved, cmd_write_tags, cmd_skip_hated, cmd_count };

		t_uint32 get_command_count() override { return cmd_count; }

		GUID get_command(t_uint32 index) override
		{
			switch (index)
			{
			case cmd_love: return guids::mainmenu_love;
			case cmd_hate: return guids::mainmenu_hate;
			case cmd_remove: return guids::mainmenu_remove_feedback;
			case cmd_sync: return guids::mainmenu_sync_feedback;
			case cmd_play_loved: return guids::mainmenu_play_loved;
			case cmd_write_tags: return guids::mainmenu_write_tags;
			case cmd_skip_hated: return guids::mainmenu_skip_hated;
			default: uBugCheck();
			}
		}

		GUID get_parent() override { return mainmenu_group; }

		static const char* target() { return prefs::check_feedback_selection.get_value() ? "selected tracks" : "playing track"; }

		void get_name(t_uint32 index, pfc::string_base& out) override
		{
			switch (index)
			{
			case cmd_love: out = PFC_string_formatter() << "Love " << target(); break;
			case cmd_hate: out = PFC_string_formatter() << "Hate " << target(); break;
			case cmd_remove: out = PFC_string_formatter() << "Remove love/hate of " << target(); break;
			case cmd_sync: out = "Sync loves/hates"; break;
			case cmd_play_loved: out = "Play loved tracks"; break;
			case cmd_skip_hated: out = "Skip hated tracks"; break;
			default: out = "Write love/hate tags"; break;
			}
		}

		bool get_description(t_uint32 index, pfc::string_base& out) override
		{
			switch (index)
			{
			case cmd_love: out = "Love on ListenBrainz; if already loved, remove the love. Shift always removes."; break;
			case cmd_hate: out = "Hate on ListenBrainz; if already hated, remove the hate. Shift always removes."; break;
			case cmd_remove: out = "Remove love/hate on ListenBrainz."; break;
			case cmd_sync: out = "Download your loves/hates from ListenBrainz for the %lb_feedback% field."; break;
			case cmd_play_loved: out = "Put loved tracks from the Media Library into the \"ListenBrainz loved\" playlist and play it."; break;
			case cmd_skip_hated: out = "Skip hated tracks when playback reaches them; a track you pick to play is not skipped."; break;
			default: out = "Write synced loves/hates to a file tag in the Media Library."; break;
			}
			return true;
		}

		bool get_display(t_uint32 index, pfc::string_base& out, t_uint32& flags) override
		{
			flags = 0;
			get_name(index, out);
			if (index == cmd_skip_hated) { if (prefs::check_skip_hated.get_value()) flags |= flag_checked; }
			else if (index == cmd_write_tags) { if (!prefs::check_feedback_tag.get_value()) flags |= flag_disabled; }
			else if (index != cmd_play_loved && !is_valid_token()) flags |= flag_disabled;
			return true;
		}

		void execute(t_uint32 index, service_ptr_t<service_base>) override
		{
			if (index == cmd_skip_hated)
			{
				prefs::check_skip_hated = !prefs::check_skip_hated.get_value();
				return;
			}
			if (index == cmd_sync)
			{
				sync_feedback(true);
				return;
			}
			if (index == cmd_play_loved)
			{
				play_loved();
				return;
			}
			if (index == cmd_write_tags)
			{
				write_all_tags();
				return;
			}
			metadb_handle_list items;
			if (prefs::check_feedback_selection.get_value())
			{
				ui_selection_manager::get()->get_selection(items);
			}
			else
			{
				metadb_handle_ptr handle;
				if (playback_control::get()->get_now_playing(handle)) items.add_item(handle);
			}
			send_feedback(items, score_for(index));
		}
	};

	FB2K_SERVICE_FACTORY_PARAMS(mainmenu_group_popup_impl, mainmenu_group, mainmenu_groups::playback, mainmenu_commands::sort_priority_dontcare, "ListenBrainz");
	FB2K_SERVICE_FACTORY(lbz_feedback_commands);

	// ---- context menu (selection) ---------------------------------------------

	FB2K_SERVICE_FACTORY_PARAMS(contextmenu_group_popup_impl, context_group, contextmenu_groups::root, "ListenBrainz", 0);

	class lbz_feedback_context : public contextmenu_item_simple
	{
	public:
		GUID get_parent() override { return context_group; }
		unsigned get_num_items() override { return 7; }

		void get_item_name(unsigned index, pfc::string_base& out) override
		{
			static const char* names[] = { "Love", "Hate", "Remove love/hate", "Sync loves/hates", "Play loved tracks", "Write love/hate tags", "Skip hated tracks" };
			out = names[index];
		}

		GUID get_item_guid(unsigned index) override
		{
			static const GUID ids[] = { guids::context_love, guids::context_hate, guids::context_remove, guids::context_sync, guids::context_play_loved, guids::context_write_tags, guids::context_skip_hated };
			return ids[index];
		}

		bool get_item_description(unsigned index, pfc::string_base& out) override
		{
			static const char* d[] = { "Love the selected tracks on ListenBrainz, or remove the love if all are loved already.", "Hate the selected tracks on ListenBrainz, or remove the hate if all are hated already.", "Remove love/hate of the selected tracks on ListenBrainz.", "Download your loves/hates from ListenBrainz.", "Put loved tracks from the Media Library into the \"ListenBrainz loved\" playlist and play it.", "Write synced loves/hates to a file tag in the Media Library.", "Skip hated tracks when playback reaches them; a track you pick to play is not skipped." };
			out = d[index];
			return true;
		}

		bool context_get_display(unsigned index, metadb_handle_list_cref data, pfc::string_base& out, unsigned& displayflags, const GUID& caller) override
		{
			const bool ok = contextmenu_item_simple::context_get_display(index, data, out, displayflags, caller);
			if (index == 6 && prefs::check_skip_hated.get_value()) displayflags |= FLAG_CHECKED;
			return ok;
		}

		void context_command(unsigned index, metadb_handle_list_cref data, const GUID&) override
		{
			if (index == 6) prefs::check_skip_hated = !prefs::check_skip_hated.get_value();
			else if (index == 3) sync_feedback(true);
			else if (index == 4) play_loved();
			else if (index == 5) write_all_tags();
			else send_feedback(data, score_for(index));
		}
	};

	FB2K_SERVICE_FACTORY(lbz_feedback_context);
}

namespace lbz
{
	// Love (1) / hate (-1) / none (0) of a track, for other parts of the component.
	int feedback_score(const file_info& info) { return get_score(info); }
}
