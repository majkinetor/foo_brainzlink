#include "stdafx.h"
#include "musicbrainz.h"
#include <algorithm>
#include <fstream>
#include <map>
#include <set>

// Seeds the MusicBrainz release editor: a local HTML page with an auto-submitting form
// POSTed to <root>/release/add, opened in the browser.
namespace lbz::mb
{
	namespace
	{
		std::string meta(const file_info& info, const char* name, size_t index = 0)
		{
			const char* v = info.meta_get(name, index);
			return v ? v : "";
		}

		std::string album_artist(const file_info& info)
		{
			std::string a = meta(info, "ALBUM ARTIST");
			if (a.empty()) a = meta(info, "ALBUMARTIST");
			return a;
		}

		std::string html_escape(const std::string& s)
		{
			std::string out;
			for (char c : s)
			{
				switch (c)
				{
				case '&': out += "&amp;"; break;
				case '<': out += "&lt;"; break;
				case '>': out += "&gt;"; break;
				case '"': out += "&quot;"; break;
				default: out += c;
				}
			}
			return out;
		}

		struct form_t
		{
			std::vector<std::pair<std::string, std::string>> fields;
			void add(const std::string& name, const std::string& value)
			{
				if (!value.empty()) fields.emplace_back(name, value);
			}
		};

		// Artist credit from a multi-value artist field and its MBIDs (matched by position when counts agree).
		void add_credit(form_t& f, const std::string& prefix, const file_info& info, const char* name_field, const char* id_field, const std::string& fallback)
		{
			size_t names = info.meta_get_count_by_name(name_field);
			size_t ids = info.meta_get_count_by_name(id_field);
			if (names <= 1)
			{
				std::string n = names ? meta(info, name_field) : fallback;
				if (n.empty()) return;
				f.add(prefix + "names.0.name", n);
				f.add(prefix + "names.0.artist.name", n);
				if (ids == 1 && is_uuid(info.meta_get(id_field, 0))) f.add(prefix + "names.0.mbid", meta(info, id_field));
				return;
			}
			for (size_t i = 0; i < names; ++i)
			{
				std::string p = prefix + "names." + std::to_string(i) + ".";
				f.add(p + "name", meta(info, name_field, i));
				f.add(p + "artist.name", meta(info, name_field, i));
				if (ids == names && is_uuid(info.meta_get(id_field, i))) f.add(p + "mbid", meta(info, id_field, i));
				if (i + 1 < names) f.add(p + "join_phrase", i + 2 == names ? " & " : ", ");
			}
		}

		std::string joined(const file_info& info, const char* field)
		{
			std::string out;
			for (size_t i = 0; i < info.meta_get_count_by_name(field); ++i) out += (out.empty() ? "" : ", ") + meta(info, field, i);
			return out;
		}

		int number(const std::string& s)
		{
			return atoi(s.c_str());
		}

		std::string lower(std::string s)
		{
			for (auto& c : s) c = (char)tolower((unsigned char)c);
			return s;
		}

		struct track_t
		{
			metadb_handle_ptr handle;
			file_info_impl info;
			int disc = 1, number = 0;
			size_t position = 0;
		};

		bool write_page(const std::string& action, const form_t& f, std::wstring& path)
		{
			wchar_t dir[MAX_PATH + 1] = {};
			if (!GetTempPathW(MAX_PATH, dir)) return false;
			path = std::wstring(dir) + L"brainzlink-release-seed.html";
			std::ofstream out(path, std::ios::binary | std::ios::trunc);
			if (!out) return false;
			out << "<!doctype html>\n<html><head><meta charset=\"utf-8\"><title>Adding release to MusicBrainz</title></head>\n"
				<< "<body onload=\"document.forms[0].submit()\">\n<p>Opening the MusicBrainz release editor...</p>\n"
				<< "<form method=\"post\" accept-charset=\"utf-8\" action=\"" << html_escape(action) << "\">\n";
			for (const auto& kv : f.fields) out << "<input type=\"hidden\" name=\"" << html_escape(kv.first) << "\" value=\"" << html_escape(kv.second) << "\">\n";
			out << "<noscript><button type=\"submit\">Continue to MusicBrainz</button></noscript>\n</form>\n</body></html>\n";
			return out.good();
		}
	}

	void seed_release(metadb_handle_list_cref handles)
	{
		std::vector<track_t> tracks;
		for (size_t i = 0; i < handles.get_count(); ++i)
		{
			track_t t;
			t.handle = handles[i];
			if (!t.handle->get_info(t.info)) continue;
			t.position = i;
			t.disc = (std::max)(1, number(meta(t.info, "DISCNUMBER")));
			t.number = number(meta(t.info, "TRACKNUMBER"));
			tracks.push_back(std::move(t));
		}
		if (tracks.empty())
		{
			popup("Select the tracks of an album to add it to MusicBrainz.", "add release");
			return;
		}

		std::set<std::pair<std::string, std::string>> albums;
		std::set<std::string> album_ids;
		bool all_have_id = true;
		for (const auto& t : tracks)
		{
			albums.insert({ meta(t.info, "ALBUM"), album_artist(t.info) });
			if (const char* id = release_mbid(t.info)) album_ids.insert(id);
			else all_have_id = false;
		}
		if (albums.size() > 1)
		{
			popup("The tracks belong to " + std::to_string(albums.size()) + " albums (by ALBUM and ALBUM ARTIST). Select the tracks of one album and try again.", "add release");
			return;
		}
		if (all_have_id && album_ids.size() == 1)
		{
			std::string id = *album_ids.begin();
			int answer = uMessageBox(core_api::get_main_window(),
				"These tracks are tagged with a MusicBrainz release already (MUSICBRAINZ_ALBUMID).\n\nYes: open that release.\nNo: add a new release anyway.",
				PFC_string_formatter() << component_name << " - add release", MB_YESNOCANCEL | MB_ICONQUESTION);
			if (answer == IDYES)
			{
				open_entity("release", id);
				return;
			}
			if (answer != IDNO) return;
		}

		const bool numbered = std::all_of(tracks.begin(), tracks.end(), [](const track_t& t) { return t.number > 0; });
		std::stable_sort(tracks.begin(), tracks.end(), [numbered](const track_t& a, const track_t& b)
			{
				if (a.disc != b.disc) return a.disc < b.disc;
				if (numbered && a.number != b.number) return a.number < b.number;
				return a.position < b.position;
			});

		const file_info& first = tracks.front().info;
		std::string release_artist = album_artist(first);
		if (release_artist.empty()) release_artist = meta(first, "ARTIST");

		form_t f;
		f.add("name", meta(first, "ALBUM"));
		if (first.meta_get_count_by_name("ALBUM ARTIST")) add_credit(f, "artist_credit.", first, "ALBUM ARTIST", "MUSICBRAINZ_ALBUMARTISTID", {});
		else if (first.meta_get_count_by_name("ALBUMARTIST")) add_credit(f, "artist_credit.", first, "ALBUMARTIST", "MUSICBRAINZ_ALBUMARTISTID", {});
		else add_credit(f, "artist_credit.", first, "ARTIST", "MUSICBRAINZ_ARTISTID", {});

		if (is_uuid(first.meta_get("MUSICBRAINZ_RELEASEGROUPID", 0))) f.add("release_group", meta(first, "MUSICBRAINZ_RELEASEGROUPID"));
		const char* type_field = first.meta_get_count_by_name("RELEASETYPE") ? "RELEASETYPE" : "MUSICBRAINZ_ALBUMTYPE";
		for (size_t i = 0; i < first.meta_get_count_by_name(type_field); ++i) f.add("type", lower(meta(first, type_field, i)));
		std::string status = meta(first, "RELEASESTATUS");
		if (status.empty()) status = meta(first, "MUSICBRAINZ_ALBUMSTATUS");
		f.add("status", lower(status));
		f.add("language", meta(first, "LANGUAGE"));
		f.add("script", meta(first, "SCRIPT"));
		std::string barcode = meta(first, "BARCODE");
		if (barcode.empty()) barcode = meta(first, "UPC");
		f.add("barcode", barcode);

		std::string date = meta(first, "DATE");
		if (date.size() >= 4 && isdigit((unsigned char)date[0]))
		{
			f.add("events.0.date.year", date.substr(0, 4));
			if (date.size() >= 7) f.add("events.0.date.month", std::to_string(number(date.substr(5, 2))));
			if (date.size() >= 10) f.add("events.0.date.day", std::to_string(number(date.substr(8, 2))));
		}
		std::string country = meta(first, "RELEASECOUNTRY");
		f.add("events.0.country", country);

		std::string label = meta(first, "LABEL");
		if (label.empty()) label = meta(first, "PUBLISHER");
		f.add("labels.0.name", label);
		if (is_uuid(first.meta_get("MUSICBRAINZ_LABELID", 0))) f.add("labels.0.mbid", meta(first, "MUSICBRAINZ_LABELID"));
		std::string catalog = meta(first, "CATALOGNUMBER");
		if (catalog.empty()) catalog = meta(first, "CATALOG #");
		f.add("labels.0.catalog_number", catalog);

		// Mediums by DISCNUMBER, in order; format left empty.
		std::map<int, int> medium_of;
		std::map<int, int> track_count;
		for (const auto& t : tracks)
		{
			if (!medium_of.count(t.disc))
			{
				int m = (int)medium_of.size();
				medium_of[t.disc] = m;
				f.add("mediums." + std::to_string(m) + ".name", meta(t.info, "DISCSUBTITLE"));
			}
			int m = medium_of[t.disc];
			int n = track_count[m]++;
			std::string p = "mediums." + std::to_string(m) + ".track." + std::to_string(n) + ".";
			f.add(p + "name", meta(t.info, "TITLE"));
			f.add(p + "number", numbered ? std::to_string(t.number) : std::to_string(n + 1));
			double length = t.info.get_length();
			if (length > 0) f.add(p + "length", std::to_string((long long)(length * 1000 + 0.5)));
			if (const char* rec = recording_mbid(t.info)) f.add(p + "recording", rec);
			if (joined(t.info, "ARTIST") != release_artist && t.info.meta_get_count_by_name("ARTIST"))
				add_credit(f, p + "artist_credit.", t.info, "ARTIST", "MUSICBRAINZ_ARTISTID", {});
		}

		f.add("edit_note", std::string("Seeded from foobar2000 ") + component_name + " " + component_version + " ( " + help_url + " )");

		std::wstring path;
		if (!write_page(root() + "/release/add", f, path))
		{
			popup("Could not write the seeding page to the temporary folder.", "add release");
			return;
		}
		ShellExecuteW(nullptr, L"open", path.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
	}
}
