#pragma once
#include <string>
#include <vector>
#include <functional>

// MusicBrainz integration: site choice, sign-in (OAuth), collections, links and release seeding.
namespace lbz::mb
{
	namespace guids
	{
		static constexpr GUID prefs_page = { 0xcc344797, 0x2d18, 0x7791, { 0xe4, 0x11, 0x48, 0x3c, 0x1e, 0x14, 0xdd, 0x00 } };
		static constexpr GUID server = { 0xa58d4252, 0x3415, 0x8ba5, { 0x7b, 0xaa, 0x8b, 0xa7, 0xc7, 0x22, 0xfe, 0x08 } };
		static constexpr GUID custom_url = { 0x274b1f47, 0x0a80, 0xa65d, { 0x3d, 0x6b, 0x87, 0xd3, 0x21, 0x11, 0x8f, 0x39 } };
		static constexpr GUID client_id = { 0x4ef06345, 0xe404, 0x4dcf, { 0xcc, 0x56, 0x79, 0x47, 0x2f, 0xe0, 0x8d, 0xd8 } };
		static constexpr GUID client_secret = { 0x959d0350, 0xf659, 0x4dfc, { 0xa4, 0x1b, 0xe5, 0xec, 0x16, 0xbd, 0x98, 0xca } };
		static constexpr GUID access_token = { 0xc301267c, 0xfc04, 0x49fa, { 0x2b, 0x9e, 0x5b, 0x09, 0x1f, 0x31, 0x64, 0xf1 } };
		static constexpr GUID refresh_token = { 0xd069265b, 0x9d53, 0xe5a5, { 0x2b, 0xed, 0xaa, 0xd4, 0x46, 0x4d, 0xe9, 0x10 } };
		static constexpr GUID token_expiry = { 0x253b56bc, 0x6ebc, 0x9539, { 0x68, 0xc3, 0xe1, 0x94, 0xfc, 0x4f, 0x62, 0x96 } };
		static constexpr GUID token_server = { 0x509ddcf2, 0x7f40, 0xf879, { 0x63, 0xa1, 0x45, 0x1b, 0x04, 0x24, 0x1b, 0x76 } };
		static constexpr GUID user = { 0x8cf2c28f, 0x6362, 0x4243, { 0xd9, 0xcb, 0x10, 0x0e, 0x7a, 0x49, 0x47, 0x05 } };
		static constexpr GUID followed = { 0xcb8d4bd0, 0x0f5a, 0x4f23, { 0xb7, 0xd9, 0x71, 0x4c, 0x19, 0x4b, 0xf3, 0xe4 } };
		static constexpr GUID sync_startup = { 0x8ec5229e, 0xa769, 0x09de, { 0x86, 0x8c, 0x63, 0xb9, 0xa6, 0x15, 0x40, 0x00 } };
		static constexpr GUID store = { 0x3ba1ff09, 0x7bde, 0xd313, { 0x2d, 0x2d, 0xe6, 0xfe, 0x77, 0xad, 0x6d, 0x56 } };
		static constexpr GUID mainmenu_group = { 0xa13f0073, 0x8c30, 0x9aa0, { 0xa1, 0x90, 0x21, 0x7b, 0x63, 0xe8, 0x31, 0x7d } };
		static constexpr GUID mainmenu_open_group = { 0x7a1c4e92, 0x3d58, 0x4b07, { 0x96, 0xe2, 0x5f, 0x0b, 0xc8, 0x31, 0xa4, 0x6d } };
		static constexpr GUID main_open_recording = { 0x4850b4b5, 0xd14e, 0x59c9, { 0x6a, 0xc5, 0x6f, 0x90, 0x97, 0xc5, 0x01, 0xa7 } };
		static constexpr GUID main_open_release = { 0xe29bc85f, 0x49fa, 0x50ce, { 0xc3, 0x95, 0x97, 0x1f, 0x92, 0x88, 0x32, 0xfc } };
		static constexpr GUID main_open_release_group = { 0xfa35cc56, 0xccfa, 0xd217, { 0x1c, 0xcc, 0x01, 0x93, 0x5b, 0xab, 0x4a, 0x4b } };
		static constexpr GUID main_open_artist = { 0xd8d3613d, 0x6a34, 0x4be4, { 0xcc, 0x8d, 0x84, 0x43, 0x21, 0xa2, 0x0f, 0xea } };
		static constexpr GUID main_open_label = { 0xa4f20d6e, 0x1b93, 0x47c5, { 0x8d, 0x2a, 0x6f, 0x91, 0xe0, 0x3b, 0x7c, 0x52 } };
		static constexpr GUID main_sync = { 0x89d52881, 0xa024, 0xc47c, { 0x08, 0xc3, 0xc1, 0x62, 0x3b, 0xa0, 0xaf, 0x8d } };
		static constexpr GUID main_log = { 0x1d14b38d, 0x079b, 0x421f, { 0xbc, 0x65, 0xa9, 0x00, 0x85, 0x8c, 0xda, 0x32 } };
		static constexpr GUID main_collections = { 0xe4b61f08, 0x92c7, 0x4d3a, { 0x85, 0x1f, 0x6b, 0x2e, 0xd0, 0x94, 0x3a, 0x57 } };
		static constexpr GUID main_sync_new = { 0x4a7e2c91, 0x6b3d, 0x4f18, { 0x9c, 0x05, 0xe2, 0x71, 0x8d, 0x3a, 0x56, 0xb4 } };
		static constexpr GUID ctx_sync_new = { 0x7d19f3a6, 0x2c84, 0x4e5b, { 0xa1, 0x7f, 0x0b, 0x92, 0x4e, 0xd6, 0x38, 0x2c } };
		static constexpr GUID main_seed = { 0xf9d8de10, 0xeded, 0x15d6, { 0xf6, 0x9b, 0xa4, 0xa7, 0x99, 0x21, 0x94, 0x33 } };
		static constexpr GUID context_item = { 0xaf52151a, 0x300d, 0x6207, { 0x2e, 0x5f, 0x5d, 0x45, 0x70, 0x21, 0x67, 0x66 } };
		static constexpr GUID ctx_open_recording = { 0x164563c6, 0xa582, 0x9b6e, { 0x24, 0x75, 0xbf, 0x85, 0x67, 0x1d, 0x90, 0xdd } };
		static constexpr GUID ctx_open_release = { 0x1f3a1d7c, 0x85bd, 0xe8f5, { 0xe6, 0xca, 0xed, 0xa9, 0xa8, 0x54, 0x18, 0x37 } };
		static constexpr GUID ctx_open_release_group = { 0x54115c55, 0xed61, 0xc88e, { 0xa2, 0xec, 0x18, 0x8d, 0x59, 0x44, 0xa6, 0xc3 } };
		static constexpr GUID ctx_open_artist = { 0x1a57bd68, 0x9767, 0x0f9a, { 0x1f, 0x6f, 0xd1, 0x28, 0x7b, 0x4f, 0x49, 0xf6 } };
		static constexpr GUID ctx_open_label = { 0x3c7e91a4, 0x58d2, 0x4f0b, { 0x9e, 0x61, 0x2a, 0xd8, 0x47, 0xc3, 0x15, 0xb9 } };
		static constexpr GUID ctx_seed = { 0xdb3c7acf, 0x2eb9, 0xe164, { 0x23, 0x4a, 0x1d, 0x40, 0x65, 0xa0, 0xaf, 0x56 } };
		static constexpr GUID ctx_sync = { 0x4789409c, 0x33f9, 0x3f02, { 0xe7, 0x5e, 0xc3, 0xd7, 0xa0, 0xa5, 0xe3, 0x2e } };
		static constexpr GUID dui_element = { 0x5f0c74a3, 0x9528, 0x1836, { 0xda, 0x9c, 0xf3, 0xab, 0x9e, 0xfc, 0x06, 0x50 } };
		static constexpr GUID cui_window = { 0xd5ef5837, 0xda8f, 0xb621, { 0x0b, 0xb8, 0xe9, 0xaf, 0xf6, 0x98, 0xb4, 0xa9 } };
		static constexpr GUID panel_filter = { 0xda3c5791, 0xa87d, 0x8bc8, { 0xa5, 0x14, 0x7d, 0x1c, 0x7e, 0x71, 0xac, 0xfc } };
		static constexpr GUID panel_sort_collections = { 0xce5b540a, 0xcd20, 0x4b0f, { 0x86, 0x0d, 0xca, 0x9e, 0x13, 0x5a, 0x76, 0x11 } };
		static constexpr GUID panel_sort_items = { 0xb3c91cc9, 0x84d6, 0x4b5f, { 0xaa, 0x0a, 0xc7, 0x46, 0x29, 0xcd, 0x83, 0x4f } };
	}

	enum server_kind { server_production, server_beta, server_test, server_custom };

	namespace prefs
	{
		extern cfg_int server;
		extern cfg_string custom_url;
		extern cfg_string client_id;
		extern cfg_string client_secret;
		extern cfg_bool sync_startup;
		extern cfg_string followed; // public collections of other editors: links or MBIDs, one per line
		extern cfg_int panel_filter;
		extern cfg_int panel_sort_collections; // 0 server order, column + 1, negative descending
		extern cfg_int panel_sort_items;
	}

	// ---- site ----------------------------------------------------------------

	// Site root without a trailing slash, e.g. https://musicbrainz.org
	std::string root_for(int kind, const char* custom);
	std::string root();
	// Built-in OAuth client for musicbrainz.org, beta and test; a custom server needs its own.
	bool has_builtin_client(int kind);

	void open_url(const std::string& url);
	// type: recording, release, release-group, artist, collection
	void open_entity(const char* type, const std::string& mbid);

	// ---- account ---------------------------------------------------------------

	bool signed_in();
	std::string user_name();
	std::string authorize_url();
	// Exchanges the code pasted from the authorize page for tokens. Runs on a worker thread;
	// done() is called in the main thread with an empty string on success, else the error.
	void finish_sign_in(const std::string& code, std::function<void(const std::string&)> done);
	void sign_out();

	// ---- collections -----------------------------------------------------------

	struct item
	{
		std::string mbid, title, artist;
		std::string group; // a release's release group, empty for recordings
	};

	struct collection
	{
		std::string id, name, type; // type: "recording" or "release"
		std::vector<item> items;
		std::string owner; // empty: the signed-in user's; otherwise another editor's public collection (read-only)
	};

	std::vector<collection> collections();
	bool has_synced();
	bool is_syncing();
	// "page 3/40" while a sync downloads collection pages; empty otherwise.
	std::string sync_progress();
	// only_new: download the items of collections not synced before; the others keep what was cached.
	// only_id: download only that collection; the others keep what was cached.
	void sync(bool interactive, bool only_new = false, const std::string& only_id = {});
	// The last sync's outcome ("Synced ..." or "Sync failed: ..."), empty before the first one.
	std::string last_sync_result();
	// Names of the collections holding the recording or the release, each once.
	std::vector<std::string> names_for(const char* recording, const char* release);

	void add_to(const std::string& collection_id, metadb_handle_list_cref tracks);
	void remove_from(const std::string& collection_id, const std::vector<std::string>& mbids);
	void remove_tracks_from(const std::string& collection_id, metadb_handle_list_cref tracks);
	void create_collection();
	void delete_collection(const std::string& id);
	// Another editor's public collection, from its link or MBID: added and synced. False: no MBID in text.
	bool follow_collection(const std::string& text);
	void unfollow_collection(const std::string& id);

	// ---- local files -----------------------------------------------------------

	const char* recording_mbid(const file_info& info);
	const char* release_mbid(const file_info& info);
	// Media Library tracks of the item's recording or release, in disc/track order. Main thread only.
	// A release not on disk falls back to another edition in its release group (group), if one is.
	metadb_handle_list local_tracks(const std::string& type, const std::string& mbid, const std::string& group = {});
	bool is_local(const std::string& type, const std::string& mbid, const std::string& group = {});
	// Fills the collection's "MB: <name>" playlist with its local tracks; plays it, starting at start_mbid if given.
	void fill_playlist(const collection& c, bool play, const std::string& start_mbid = {});

	// ---- views -----------------------------------------------------------------

	// Windows that get WM_MB_CHANGED when collections or the library change.
	static constexpr UINT WM_MB_CHANGED = WM_APP + 0x4d42;
	void register_view(HWND wnd);
	void unregister_view(HWND wnd);
	void notify_views();
	// Recording or release MBIDs of Media Library tracks changed: rebuild the index, refresh the views.
	void local_changed();

	// ---- log -------------------------------------------------------------------

	// Adds a timestamped line to the MusicBrainz log (Playback > MusicBrainz > Log); console: also to the console.
	// Any thread.
	void log_line(const std::string& line, bool console = false);
	// Opens the log window, or brings it to the front. Main thread only.
	void show_log();
	// Opens the collections panel in a window of its own (or brings it up).
	void show_collections_window();

	// ---- seeding ---------------------------------------------------------------

	void seed_release(metadb_handle_list_cref tracks);

	void popup(const std::string& msg, const char* title);
}
