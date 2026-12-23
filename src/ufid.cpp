#include "stdafx.h"
#include "ufid.h"
#include "musicbrainz.h"

#include <mutex>
#include <thread>
#include <unordered_map>
#include <unordered_set>

namespace lbz::ufid
{
	namespace
	{
		std::mutex lock;
		std::unordered_map<std::string, std::string> recordings; // release track MBID -> recording MBID
		std::unordered_set<std::string> tried;                   // paths read, found or not

		std::string lower(std::string s)
		{
			for (auto& c : s) c = (char)tolower((unsigned char)c);
			return s;
		}

		const char* meta(const file_info& info, const char* name, const char* alt)
		{
			const char* v = info.meta_get(name, 0);
			if (!is_uuid(v)) v = info.meta_get(alt, 0);
			return is_uuid(v) ? v : nullptr;
		}

		const char* release_track(const file_info& info)
		{
			return meta(info, "MUSICBRAINZ_RELEASETRACKID", "MUSICBRAINZ RELEASE TRACK ID");
		}

		// The MusicBrainz UFID of the file's ID3v2 tag, lowercase, or empty.
		std::string read(const char* path)
		{
			try
			{
				abort_callback_dummy abort;
				file::ptr f;
				filesystem::g_open_read(f, path, abort);
				uint8_t h[10];
				if (f->read(h, sizeof h, abort) != sizeof h || memcmp(h, "ID3", 3) != 0) return {};
				size_t size = ((h[6] & 0x7f) << 21) | ((h[7] & 0x7f) << 14) | ((h[8] & 0x7f) << 7) | (h[9] & 0x7f);
				std::string tag(std::min<size_t>(size, 64 << 20), '\0');
				tag.resize(f->read(tag.data(), tag.size(), abort));
				// Frame: "UFID", 4 size bytes, 2 flag bytes, owner, NUL, identifier.
				static const std::string owner = "http://musicbrainz.org";
				for (size_t p = tag.find("UFID"); p != std::string::npos; p = tag.find("UFID", p + 4))
				{
					const size_t o = p + 10, id = o + owner.size() + 1;
					if (id + 36 > tag.size() || tag.compare(o, owner.size(), owner) != 0 || tag[o + owner.size()] != '\0') continue;
					std::string mbid = tag.substr(id, 36);
					if (is_uuid(mbid.c_str())) return lower(mbid);
				}
			}
			catch (const std::exception&) {}
			return {};
		}

		// The Media Library's MP3s, read in the background when it loads and as tracks are added.
		void learn_async(metadb_handle_list items)
		{
			std::thread([items]()
				{
					size_t found = 0;
					for (size_t i = 0; i < items.get_count(); ++i) if (learn(items[i])) ++found;
					if (found) fb2k::inMainThread([found]()
						{
							mb::log_line("Recording MBIDs read from the UFID frame of " + std::to_string(found) + " MP3(s) without a MUSICBRAINZ_TRACKID tag");
							mb::local_changed();
						});
				}).detach();
		}

		class library_watch : public library_callback_v2
		{
		public:
			void on_library_initialized() override
			{
				metadb_handle_list all;
				library_manager::get()->get_all_items(all);
				learn_async(all);
			}
			void on_items_added(metadb_handle_list_cref items) override { learn_async(items); }
			void on_items_removed(metadb_handle_list_cref) override {}
			void on_items_modified(metadb_handle_list_cref items) override { learn_async(items); }
			void on_items_modified_v2(metadb_handle_list_cref items, metadb_io_callback_v2_data&) override { on_items_modified(items); }
		};

		FB2K_SERVICE_FACTORY(library_watch);
	}

	std::string file_id(const char* path) { return read(path); }

    const char* recording_for(const file_info& info)
	{
		const char* rt = release_track(info);
		if (!rt) return nullptr;
		std::lock_guard<std::mutex> g(lock);
		auto it = recordings.find(lower(rt));
		// Elements of an unordered_map keep their address; none is ever erased.
		return it != recordings.end() ? it->second.c_str() : nullptr;
	}

	bool learn(const metadb_handle_ptr& track)
	{
		if (!track.is_valid()) return false;
		const char* path = track->get_path();
		const size_t n = strlen(path);
		if (n < 4 || _stricmp(path + n - 4, ".mp3") != 0) return false;
		metadb_info_container::ptr ref;
		if (!track->get_info_ref(ref)) return false;
		const file_info& info = ref->info();
		const char* rt = release_track(info);
		if (!rt || meta(info, "MUSICBRAINZ_TRACKID", "MUSICBRAINZ TRACK ID")) return false;
		const std::string key = lower(rt);
		{
			std::lock_guard<std::mutex> g(lock);
			if (recordings.count(key) || !tried.insert(path).second) return false;
		}
		const std::string mbid = read(path);
		if (mbid.empty()) return false;
		std::lock_guard<std::mutex> g(lock);
		recordings.emplace(key, mbid);
		return true;
	}
}
