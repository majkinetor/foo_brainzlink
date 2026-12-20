#pragma once
#include "cache.h"

namespace lbz
{
	namespace prefs
	{
		namespace defaults
		{
			static constexpr bool check_enabled = false;
			static constexpr bool check_artist_first = true;
			static constexpr bool check_library = false;
			static constexpr bool check_skip = false;
			static constexpr bool check_client_details = true;
			static constexpr bool check_feedback_selection = false;
			static constexpr bool check_feedback_sync = true;
			static constexpr bool check_feedback_tag = false;
			static constexpr const char* str_feedback_tag = "LBLOVE";
			static constexpr bool check_skip_hated = false;
			static constexpr bool check_radio = false;
			static constexpr bool check_radio_split = false;
			static constexpr int int_radio_seconds = 60;
			static constexpr const char* str_radio_tags = "radio";
			static constexpr bool check_file_tags = false;
			static constexpr const char* str_file_tags = "GENRE";
			static constexpr const char* str_tag_separators = ",;/";

			static constexpr const char* str_user_token = "";
			static constexpr const char* str_api_url = "https://api.listenbrainz.org/1";
			static constexpr const char* str_query = "%genre% IS k-pop";

			static constexpr const char* str_cache = "null";
		}

		extern cfg_bool check_enabled;
		extern cfg_bool check_artist_first;
		extern cfg_bool check_library;
		extern cfg_bool check_skip;
		extern cfg_bool check_client_details;
		extern cfg_bool check_feedback_selection;
		extern cfg_bool check_feedback_sync;
		extern cfg_bool check_feedback_tag;
		extern cfg_string str_feedback_tag;
		extern cfg_bool check_skip_hated;
		extern cfg_bool check_radio;
		extern cfg_bool check_radio_split;
		extern cfg_int int_radio_seconds;
		extern cfg_string str_radio_tags;
		extern cfg_bool check_file_tags;
		extern cfg_string str_file_tags;
		extern cfg_string str_tag_separators;

		extern cfg_string str_user_token;
		extern cfg_string str_api_url;
		extern cfg_string str_query;

		extern listen_cache cache;

		// Legacy cache configuration, only used for migrations
		extern cfg_string str_cache;
	}

	// API root URL, e.g. https://api.listenbrainz.org/1, without a trailing slash.
	// Older settings stored the full .../submit-listens endpoint; that suffix is dropped.
	static std::string get_api_root()
	{
		std::string url = prefs::str_api_url.get_ptr();
		while (!url.empty() && (url.back() == '/' || url.back() == ' ')) url.pop_back();
		static const std::string suffix = "/submit-listens";
		if (url.size() >= suffix.size() && url.compare(url.size() - suffix.size(), suffix.size(), suffix) == 0)
		{
			url.erase(url.size() - suffix.size());
		}
		while (!url.empty() && url.back() == '/') url.pop_back();
		return url.empty() ? std::string(prefs::defaults::str_api_url) : url;
	}

	// Returns true, if the API root URL is the default ListenBrainz service.
	static bool is_listenbrainz()
	{
		return get_api_root() == prefs::defaults::str_api_url;
	}

	static bool is_valid_token()
	{
		// empty token
		if (prefs::str_user_token.get_ptr() == nullptr) return false;
		// Default ListenBrainz service
		if (is_listenbrainz()) return is_uuid(prefs::str_user_token.get_ptr());
		// Custom server
		if (strlen(prefs::str_user_token.get_ptr()) > 0) return true;

		return false;
	}
}
