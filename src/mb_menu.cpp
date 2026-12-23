#include "stdafx.h"
#include "musicbrainz.h"
#include "ufid.h"
#include <memory>
#include <set>

// MusicBrainz menus: Playback > MusicBrainz (playing track, active playlist) and the
// right-click MusicBrainz submenu (selection), including the dynamic collection submenus.
namespace lbz::mb
{
	namespace
	{
		enum entity { e_recording, e_release, e_release_group, e_artist, e_label, e_count };

		struct entity_def
		{
			const char* path;      // URL segment
			const char* search;    // search type
			const char* tag;       // MBID tag
			const char* alt_tag;   // MusicBrainz Picard / foobar2000 alternative name
			const char* label;
		};

		const entity_def entities[e_count] = {
			{ "recording", "recording", "MUSICBRAINZ_TRACKID", "MUSICBRAINZ TRACK ID", "recording" },
			{ "release", "release", "MUSICBRAINZ_ALBUMID", "MUSICBRAINZ ALBUM ID", "release" },
			{ "release-group", "release_group", "MUSICBRAINZ_RELEASEGROUPID", "MUSICBRAINZ RELEASE GROUP ID", "release group" },
			{ "artist", "artist", "MUSICBRAINZ_ARTISTID", "MUSICBRAINZ ARTIST ID", "artist" },
			{ "label", "label", "MUSICBRAINZ_LABELID", "MUSICBRAINZ LABEL ID", "label" },
		};

		static constexpr size_t open_cap = 10;

		std::string meta(const file_info& info, const char* name)
		{
			const char* v = info.meta_get(name, 0);
			return v ? v : "";
		}

		const char* entity_mbid(const file_info& info, const entity_def& e)
		{
			const char* m = info.meta_get(e.tag, 0);
			if (!is_uuid(m)) m = info.meta_get(e.alt_tag, 0);
			return is_uuid(m) ? m : nullptr;
		}

		std::string search_query(const file_info& info, entity which)
		{
			const bool track_artist = which == e_recording || which == e_artist;
			std::string artist = track_artist ? "" : meta(info, "ALBUM ARTIST");
			if (artist.empty() && !track_artist) artist = meta(info, "ALBUMARTIST");
			if (artist.empty()) artist = meta(info, "ARTIST");
			switch (which)
			{
			case e_recording: return meta(info, "TITLE") + (artist.empty() ? "" : " " + artist);
			case e_release:
			case e_release_group: return meta(info, "ALBUM") + (artist.empty() ? "" : " " + artist);
			case e_label: { std::string l = meta(info, "LABEL"); return l.empty() ? meta(info, "PUBLISHER") : l; }
			default: return artist;
			}
		}

		std::string url_encode(const std::string& s)
		{
			pfc::string8 out;
			pfc::urlEncode(out, s.c_str());
			return out.get_ptr();
		}

		// Opens the distinct entities of the tracks (at most open_cap); a track without the MBID opens a search.
		void open_tracks(metadb_handle_list_cref tracks, entity which)
		{
			const entity_def& e = entities[which];
			std::vector<std::string> urls;
			std::set<std::string> seen;
			const std::string base = root();
			for (size_t i = 0; i < tracks.get_count() && urls.size() < open_cap; ++i)
			{
				if (which == e_recording) ufid::learn(tracks[i]); // an MP3's recording MBID may be only in its UFID frame
				metadb_info_container::ptr ref;
				if (!tracks[i]->get_info_ref(ref)) continue;
				const file_info& info = ref->info();
				std::string url;
				if (const char* m = which == e_recording ? recording_mbid(info) : entity_mbid(info, e)) url = base + "/" + e.path + "/" + m;
				else
				{
					std::string q = search_query(info, which);
					while (!q.empty() && q.back() == ' ') q.pop_back();
					if (q.empty()) continue;
					url = base + "/search?type=" + e.search + "&method=indexed&query=" + url_encode(q);
				}
				if (seen.insert(url).second) urls.push_back(url);
			}
			if (urls.empty())
			{
				popup(std::string("Nothing to open: the tracks have no ") + e.tag + " tag and no tags to search by.", "open");
				return;
			}
			for (const auto& u : urls) open_url(u);
		}

		metadb_handle_list playing_or_selected()
		{
			metadb_handle_list out;
			metadb_handle_ptr h;
			if (playback_control::get()->get_now_playing(h)) out.add_item(h);
			else ui_selection_manager::get()->get_selection(out);
			return out;
		}

		metadb_handle_list active_playlist()
		{
			metadb_handle_list out;
			playlist_manager::get()->activeplaylist_get_all_items(out);
			return out;
		}

		// Collections that hold at least one of the tracks (by recording or release MBID).
		bool holds_any(const collection& c, metadb_handle_list_cref tracks)
		{
			std::set<std::string> have;
			for (const auto& i : c.items) have.insert(i.mbid);
			for (size_t i = 0; i < tracks.get_count(); ++i)
			{
				metadb_info_container::ptr ref;
				if (!tracks[i]->get_info_ref(ref)) continue;
				const char* m = c.type == "recording" ? recording_mbid(ref->info()) : release_mbid(ref->info());
				if (m && have.count(m)) return true;
			}
			return false;
		}

		std::string collection_label(const collection& c)
		{
			return c.name + (c.type == "release" ? " (releases)" : "");
		}
	}

	// ---- main menu: Playback > MusicBrainz ---------------------------------------

	FB2K_SERVICE_FACTORY_PARAMS(mainmenu_group_popup_impl, guids::mainmenu_group, mainmenu_groups::playback, mainmenu_commands::sort_priority_dontcare, "MusicBrainz");
	FB2K_SERVICE_FACTORY_PARAMS(mainmenu_group_popup_impl, guids::mainmenu_open_group, guids::mainmenu_group, mainmenu_commands::sort_priority_base, "Open");

	namespace
	{
		const char* const open_names[e_count] = { "Recording", "Release", "Release group", "Artist", "Label" };
	}

	class mb_main_open : public mainmenu_commands
	{
	public:
		t_uint32 get_command_count() override { return e_count; }

		GUID get_command(t_uint32 index) override
		{
			static const GUID ids[] = { guids::main_open_recording, guids::main_open_release, guids::main_open_release_group, guids::main_open_artist, guids::main_open_label };
			if (index >= e_count) uBugCheck();
			return ids[index];
		}

		GUID get_parent() override { return guids::mainmenu_open_group; }

		void get_name(t_uint32 index, pfc::string_base& out) override { out = open_names[index]; }

		bool get_description(t_uint32 index, pfc::string_base& out) override
		{
			out = PFC_string_formatter() << "Open the playing track's " << entities[index].label << " on MusicBrainz (the selection when nothing plays).";
			return true;
		}

		void execute(t_uint32 index, service_ptr_t<service_base>) override { open_tracks(playing_or_selected(), (entity)index); }
	};

	FB2K_SERVICE_FACTORY(mb_main_open);

	class mb_main_commands : public mainmenu_commands
	{
	public:
		enum { cmd_sync, cmd_sync_new, cmd_seed, cmd_log, cmd_count };

		t_uint32 get_command_count() override { return cmd_count; }

		GUID get_command(t_uint32 index) override
		{
			static const GUID ids[] = { guids::main_sync, guids::main_sync_new, guids::main_seed, guids::main_log };
			if (index >= cmd_count) uBugCheck();
			return ids[index];
		}

		GUID get_parent() override { return guids::mainmenu_group; }

		void get_name(t_uint32 index, pfc::string_base& out) override
		{
			static const char* names[] = { "Sync collections", "Sync new collections", "Add release to MusicBrainz from playlist...", "Log" };
			out = names[index];
		}

		bool get_description(t_uint32 index, pfc::string_base& out) override
		{
			if (index == cmd_sync) out = "Download your MusicBrainz recording and release collections.";
			else if (index == cmd_sync_new) out = "Download only the collections not synced yet; the synced ones keep their items.";
			else if (index == cmd_seed) out = "Open the MusicBrainz release editor pre-filled from the tracks of the active playlist.";
			else out = "Show what BrainzLink's MusicBrainz features did: sign-in, sync, requests and collection changes.";
			return true;
		}

		bool get_display(t_uint32 index, pfc::string_base& out, t_uint32& flags) override
		{
			flags = 0;
			get_name(index, out);
			if ((index == cmd_sync || index == cmd_sync_new) && (!signed_in() || is_syncing())) flags |= flag_disabled;
			return true;
		}

		void execute(t_uint32 index, service_ptr_t<service_base>) override
		{
			if (index == cmd_sync) sync(true);
			else if (index == cmd_sync_new) sync(true, true);
			else if (index == cmd_seed) seed_release(active_playlist());
			else show_log();
		}
	};

	FB2K_SERVICE_FACTORY(mb_main_commands);

	// ---- context menu: MusicBrainz ------------------------------------------------

	namespace
	{
		static constexpr GUID context_group = { 0x6b0e5f4a, 0x1d7c, 0x4b2e, { 0x9a, 0x3f, 0x52, 0xc1, 0x8e, 0x07, 0xd4, 0x6b } };
		static constexpr GUID context_open_group = { 0x5e2b8d17, 0xc4a3, 0x4f96, { 0xb0, 0x7d, 0x13, 0xe9, 0x6a, 0x2c, 0x84, 0xf1 } };
		static constexpr GUID ctx_add = { 0x2f8a6c13, 0x9e47, 0x4d05, { 0xb1, 0x6e, 0x3c, 0x5a, 0x92, 0x7f, 0x0e, 0x84 } };
		static constexpr GUID ctx_remove = { 0x91d4e7b2, 0x5a0c, 0x4f68, { 0x8e, 0x23, 0xa7, 0x1b, 0x6d, 0xc4, 0x39, 0xf0 } };
	}

	FB2K_SERVICE_FACTORY_PARAMS(contextmenu_group_popup_impl, context_group, contextmenu_groups::root, "MusicBrainz", 0);
	FB2K_SERVICE_FACTORY_PARAMS(contextmenu_group_popup_impl, context_open_group, context_group, "Open", -1);

	class mb_context_open : public contextmenu_item_simple
	{
	public:
		GUID get_parent() override { return context_open_group; }
		unsigned get_num_items() override { return e_count; }

		void get_item_name(unsigned index, pfc::string_base& out) override { out = open_names[index]; }

		GUID get_item_guid(unsigned index) override
		{
			static const GUID ids[] = { guids::ctx_open_recording, guids::ctx_open_release, guids::ctx_open_release_group, guids::ctx_open_artist, guids::ctx_open_label };
			return ids[index];
		}

		bool get_item_description(unsigned index, pfc::string_base& out) override
		{
			out = PFC_string_formatter() << "Open the " << entities[index].label << " of the selected tracks on MusicBrainz, or a search when the MBID tag is missing.";
			return true;
		}

		void context_command(unsigned index, metadb_handle_list_cref data, const GUID&) override { open_tracks(data, (entity)index); }
	};

	FB2K_SERVICE_FACTORY(mb_context_open);

	class mb_context_static : public contextmenu_item_simple
	{
	public:
		enum { i_seed, i_sync, i_sync_new, i_tag, i_count };

		GUID get_parent() override { return context_group; }
		unsigned get_num_items() override { return i_count; }

		void get_item_name(unsigned index, pfc::string_base& out) override
		{
			static const char* names[] = { "Add release to MusicBrainz...", "Sync collections", "Sync new collections", "Tag files..." };
			out = names[index];
		}

		GUID get_item_guid(unsigned index) override
		{
			static const GUID ids[] = { guids::ctx_seed, guids::ctx_sync, guids::ctx_sync_new, {0xae9040d1,0xec30,0x4b9c,{0xa4,0x22,0x72,0xfd,0x81,0xd1,0xa9,0x23}} };
			return ids[index];
		}

		double get_sort_priority() override { return 0; }

		bool get_item_description(unsigned index, pfc::string_base& out) override
		{
			if (index == i_tag) out = "Match files to MusicBrainz releases and review tag changes.";
			else if (index == i_seed) out = "Open the MusicBrainz release editor pre-filled from the selected tracks of one album.";
			else if (index == i_sync_new) out = "Download only the collections not synced yet; the synced ones keep their items.";
			else out = "Download your MusicBrainz recording and release collections.";
			return true;
		}

		bool context_get_display(unsigned index, metadb_handle_list_cref data, pfc::string_base& out, unsigned& flags, const GUID&) override
		{
			flags = 0;
			get_item_name(index, out);
			if ((index == i_sync || index == i_sync_new) && (!signed_in() || is_syncing())) flags |= FLAG_DISABLED_GRAYED;
			return true;
		}

		void context_command(unsigned index, metadb_handle_list_cref data, const GUID&) override
		{
			if (index == i_tag) tag_files(data);
			else if (index == i_seed) seed_release(data);
			else sync(true, index == i_sync_new);
		}
	};

	FB2K_SERVICE_FACTORY(mb_context_static);

	namespace
	{
		class collection_leaf : public contextmenu_item_node_leaf
		{
		public:
			collection_leaf(const collection& c, bool add) : m_id(c.id), m_name(collection_label(c)), m_add(add) {}

			bool get_display_data(pfc::string_base& out, unsigned& flags, metadb_handle_list_cref, const GUID&) override
			{
				out = m_name.c_str();
				flags = 0;
				return true;
			}

			void execute(metadb_handle_list_cref data, const GUID&) override
			{
				if (m_add) add_to(m_id, data);
				else remove_tracks_from(m_id, data);
			}

			bool get_description(pfc::string_base& out) override
			{
				out = PFC_string_formatter() << (m_add ? "Add the selected tracks to the MusicBrainz collection " : "Remove the selected tracks from the MusicBrainz collection ") << m_name.c_str();
				return true;
			}

			GUID get_guid() override { return pfc::guid_null; }
			bool is_mappable_shortcut() override { return false; }

		private:
			std::string m_id, m_name;
			bool m_add;
		};

		class collections_popup : public contextmenu_item_node_root_popup
		{
		public:
			collections_popup(bool add, metadb_handle_list_cref data) : m_add(add)
			{
				for (const auto& c : collections())
					if (c.owner.empty() && (add || holds_any(c, data))) m_children.push_back(std::make_unique<collection_leaf>(c, add));
			}

			bool get_display_data(pfc::string_base& out, unsigned& flags, metadb_handle_list_cref, const GUID&) override
			{
				out = m_add ? "Add to collection" : "Remove from collection";
				flags = 0;
				return !m_children.empty();
			}

			t_size get_children_count() override { return m_children.size(); }
			contextmenu_item_node* get_child(t_size index) override { return index < m_children.size() ? m_children[index].get() : nullptr; }
			GUID get_guid() override { return m_add ? ctx_add : ctx_remove; }
			bool is_mappable_shortcut() override { return false; }

		private:
			bool m_add;
			std::vector<std::unique_ptr<collection_leaf>> m_children;
		};
	}

	class mb_context_collections : public contextmenu_item_v2
	{
	public:
		GUID get_parent() override { return context_group; }
		double get_sort_priority() override { return -1; }
		unsigned get_num_items() override { return 2; }

		contextmenu_item_node_root* instantiate_item(unsigned index, metadb_handle_list_cref data, const GUID&) override
		{
			return new collections_popup(index == 0, data);
		}

		GUID get_item_guid(unsigned index) override { return index == 0 ? ctx_add : ctx_remove; }
		void get_item_name(unsigned index, pfc::string_base& out) override { out = index == 0 ? "Add to collection" : "Remove from collection"; }
		bool get_item_description(unsigned index, pfc::string_base& out) override
		{
			out = index == 0 ? "Add the selected tracks to one of your MusicBrainz collections." : "Remove the selected tracks from one of your MusicBrainz collections.";
			return true;
		}
		t_enabled_state get_enabled_state(unsigned) override { return DEFAULT_ON; }
		void item_execute_simple(unsigned, const GUID&, metadb_handle_list_cref, const GUID&) override {}
	};

	FB2K_SERVICE_FACTORY(mb_context_collections);
}
