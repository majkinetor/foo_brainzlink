#include "stdafx.h"
#include <sstream>
#include "musicbrainz.h"
#include "ufid.h"
#include <winhttp.h>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <exception>
#include <functional>
#include <map>
#include <mutex>
#include <set>
#include <thread>
#include <unordered_map>

#pragma comment(lib, "winhttp.lib")

#ifndef WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_1
#define WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_1 0x00000200
#endif
#ifndef WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2
#define WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2 0x00000800
#endif

// MusicBrainz core: site, OAuth sign-in, the web service (rate limited), the collection store,
// the %mb_collections% field and the Media Library index used to find local tracks.
namespace lbz::mb
{
	namespace prefs
	{
		cfg_int server(guids::server, server_production);
		cfg_string custom_url(guids::custom_url, "");
		cfg_string client_id(guids::client_id, "");
		cfg_string client_secret(guids::client_secret, "");
		cfg_bool sync_startup(guids::sync_startup, false);
		cfg_string followed(guids::followed, "");
		cfg_int panel_filter(guids::panel_filter, 0);
		cfg_int panel_sort_collections(guids::panel_sort_collections, 0);
		cfg_int panel_sort_items(guids::panel_sort_items, 0);
	}

	namespace
	{
		// BrainzLink's installed applications. The musicbrainz.org one also works on beta.musicbrainz.org,
		// which shares its database; test.musicbrainz.org has its own. Installed-application secrets are not confidential.
		static constexpr const char* builtin_client_id = "18sTsymwYNjSOM9xkYZ4T77GE8T02fYHgzJwvSsZytI";
		static constexpr const char* builtin_client_secret = "XYgxal0idsB--RLo0PhfAevuIttE4MTYDlJgF-Jzlp4";
		static constexpr const char* test_client_id = "Ye-yEzxo8ReibW0f4FhMT_3TbxCGhKSZNcSmOUJe7wY";
		static constexpr const char* test_client_secret = "ZFATcDDztq2x1iZcoWsoRpPrZL8fzLhiEBGK4TqOspk";
		static constexpr const char* oob_redirect = "urn:ietf:wg:oauth:2.0:oob";

		// Token state; read and written on the main thread only.
		cfg_string cfg_access_token(guids::access_token, "");
		cfg_string cfg_refresh_token(guids::refresh_token, "");
		cfg_int_t<t_int64> cfg_token_expiry(guids::token_expiry, 0);
		cfg_string cfg_token_server(guids::token_server, "");
		cfg_string cfg_user(guids::user, "");

		std::string user_agent()
		{
			return std::string("BrainzLink/") + component_version + " ( " + help_url + " )";
		}

		std::string url_encode(const std::string& s)
		{
			pfc::string8 out;
			pfc::urlEncode(out, s.c_str());
			return out.get_ptr();
		}

		int64_t now_seconds()
		{
			return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
		}

		// ---- HTTP (WinHTTP: the foobar2000 client has no PUT or DELETE) ----------

		struct response
		{
			int status = 0;
			bool has_retry_after = false;
			int retry_after = 0;    // seconds, from Retry-After
			std::string rate_who;   // X-RateLimit-Who: whose budget ran out ("global" is MusicBrainz's own load)
			std::string body;
		};

		struct hinternet
		{
			HINTERNET h = nullptr;
			hinternet(HINTERNET v) : h(v) {}
			~hinternet() { if (h) WinHttpCloseHandle(h); }
			operator HINTERNET() const { return h; }
		};

		std::wstring wide(const std::string& s)
		{
			return std::wstring(pfc::stringcvt::string_wide_from_utf8(s.c_str()).get_ptr());
		}

		[[noreturn]] void fail(const char* what)
		{
			throw std::runtime_error(std::string(what) + " failed (error " + std::to_string(GetLastError()) + ")");
		}

		// Throws on network errors; any HTTP status is returned.
		response http(const char* method, const std::string& url, const std::string& headers, const std::string& body)
		{
			std::wstring wurl = wide(url);
			URL_COMPONENTS uc = {};
			uc.dwStructSize = sizeof(uc);
			uc.dwSchemeLength = (DWORD)-1;
			uc.dwHostNameLength = (DWORD)-1;
			uc.dwUrlPathLength = (DWORD)-1;
			uc.dwExtraInfoLength = (DWORD)-1;
			if (!WinHttpCrackUrl(wurl.c_str(), 0, 0, &uc)) throw std::runtime_error("invalid URL: " + url);
			std::wstring host(uc.lpszHostName, uc.dwHostNameLength);
			std::wstring path(uc.lpszUrlPath, uc.dwUrlPathLength + uc.dwExtraInfoLength);
			if (path.empty()) path = L"/";

			hinternet session(WinHttpOpen(wide(user_agent()).c_str(), WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0));
			if (!session) fail("WinHttpOpen");
			DWORD protocols = WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_1 | WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2;
			WinHttpSetOption(session, WINHTTP_OPTION_SECURE_PROTOCOLS, &protocols, sizeof(protocols));
			WinHttpSetTimeouts(session, 10000, 15000, 30000, 60000);

			hinternet connection(WinHttpConnect(session, host.c_str(), uc.nPort, 0));
			if (!connection) fail("Connecting");
			std::wstring wmethod = wide(method);
			hinternet request(WinHttpOpenRequest(connection, wmethod.c_str(), path.c_str(), nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, uc.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0));
			if (!request) fail("Opening the request");

			std::wstring wheaders = wide(headers);
			if (!WinHttpSendRequest(request, wheaders.empty() ? WINHTTP_NO_ADDITIONAL_HEADERS : wheaders.c_str(), wheaders.empty() ? 0 : (DWORD)-1L,
				body.empty() ? WINHTTP_NO_REQUEST_DATA : (LPVOID)body.data(), (DWORD)body.size(), (DWORD)body.size(), 0)) fail("Sending the request");
			if (!WinHttpReceiveResponse(request, nullptr)) fail("Receiving the response");

			response r;
			DWORD status = 0, size = sizeof(status);
			WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &status, &size, WINHTTP_NO_HEADER_INDEX);
			r.status = (int)status;
			auto header = [&request](const wchar_t* name, std::wstring& out)
				{
					wchar_t buf[128] = {};
					wcsncpy_s(buf, name, _TRUNCATE);
					DWORD size = sizeof(buf);
					if (!WinHttpQueryHeaders(request, WINHTTP_QUERY_CUSTOM, name, buf, &size, WINHTTP_NO_HEADER_INDEX)) return false;
					out = buf;
					return true;
				};
			std::wstring v;
			if (header(L"Retry-After", v))
			{
				r.has_retry_after = true;
				r.retry_after = (std::max)(0, _wtoi(v.c_str()));
			}
			if (header(L"X-RateLimit-Who", v)) r.rate_who = pfc::stringcvt::string_utf8_from_wide(v.c_str()).get_ptr();
			for (;;)
			{
				DWORD avail = 0;
				if (!WinHttpQueryDataAvailable(request, &avail)) fail("Reading the response");
				if (avail == 0) break;
				std::string chunk(avail, '\0');
				DWORD read = 0;
				if (!WinHttpReadData(request, &chunk[0], avail, &read)) fail("Reading the response");
				r.body.append(chunk.data(), read);
			}
			return r;
		}

		// ---- network gate --------------------------------------------------------
		// A C++ port of the parts of String Theory's MusicBrainz gate (musicbrainz-userscripts,
		// dev/net/mb-gate.mjs) that matter in one process:
		//   - requests are paced by their STARTS, not completions, so several run at once: a start
		//     slot every gap_ms with a burst of `burst` after a quiet spell (GCRA: tat is the
		//     theoretical arrival time of the next background request);
		//   - an interactive request (a click) has its own lane (itat) and doesn't queue behind a sync;
		//   - a 429/503 holds everyone until `cool`. Retry-After is a floor (MusicBrainz sends 0) of
		//     1 s; X-RateLimit-Who: global is MusicBrainz's own load, so it holds a flat second, while
		//     any other throttle grows with `hot`, the throttles in a row. Jitter spreads the waiters,
		//     and the hold moves the whole queue later so it keeps its order;
		//   - a retry goes to the head of the queue (rhead), not the end.
		// MusicBrainz publishes one request a second per IP, but its 503s follow its own load more than
		// our pace; String Theory runs eight a second (#1095 there).
		namespace gate
		{
			using clock = std::chrono::steady_clock;
			using ms = std::chrono::milliseconds;
			constexpr ms gap{ 125 }, max_hold{ 60000 }, hot_window{ 30000 };
			constexpr int burst = 4, max_hot = 6, jitter_ms = 500;
			constexpr auto give_up_after = std::chrono::seconds(90);

			std::mutex m;
			clock::time_point tat, itat, rhead, cool;
			int hot = 0;

			clock::time_point book(bool interactive, bool retry)
			{
				std::lock_guard<std::mutex> lock(m);
				const auto now = clock::now();
				const ms lead = hot ? ms(0) : gap * (burst - 1);
				clock::time_point at;
				if (interactive)
				{
					// no burst while a sync is queued past now: the two lanes bursting together draw a 503
					const bool busy = tat > (std::max)(now, itat);
					at = (std::max)({ now, busy ? itat : itat - lead, cool });
					itat = (std::max)(itat, at) + gap;
				}
				else if (retry)
				{
					at = (std::max)({ now, cool, rhead });
					rhead = at + gap;
					if (tat > at) tat += gap;
				}
				else
				{
					at = (std::max)({ now, tat - lead, cool });
					tat = (std::max)(tat, at) + gap;
				}
				return at;
			}

			// Waits for a start slot; a hold that appears meanwhile sends it back to book again.
			void wait(bool interactive, bool retry)
			{
				for (;;)
				{
					auto at = book(interactive, retry);
					std::this_thread::sleep_until(at);
					std::lock_guard<std::mutex> lock(m);
					if (clock::now() >= cool) return;
					retry = true;
				}
			}

			// Records an answer; true when it was a throttle (429/503) and the request should be retried.
			bool answer(const response& r, ms& held)
			{
				std::lock_guard<std::mutex> lock(m);
				const auto now = clock::now();
				if (r.status == 429 || r.status == 503)
				{
					const bool load = _stricmp(r.rate_who.c_str(), "global") == 0;
					if (now > cool + hot_window) hot = 0;
					if (!load && now >= cool) hot = (std::min)(hot + 1, max_hot);
					ms hold = (std::max)(ms(1000), ms(r.retry_after * 1000LL));
					if (!load && !r.has_retry_after) hold *= (std::max)(1, hot);
					hold += ms(rand() % (jitter_ms + 1));
					hold = (std::min)(hold, max_hold);
					const auto from = (std::max)(now, cool);
					cool = (std::max)(cool, now + hold);
					const auto d = cool - from;
					if (d > clock::duration::zero())
						for (auto* t : { &tat, &itat, &rhead })
							if (*t > now) *t += d;
					held = std::chrono::duration_cast<ms>(cool - now);
					return true;
				}
				if (hot && r.status >= 200 && r.status < 500) hot = now > cool + hot_window ? 0 : hot - 1;
				return false;
			}
		}

		// Every MusicBrainz request goes through the gate. A throttled one is retried until it has
		// tried for give_up_after; the last answer is returned either way.
		// The URL as the log shows it: no scheme, host or fmt=json.
		std::string shown_url(const std::string& url)
		{
			std::string u = url;
			size_t p = u.find("://");
			if (p != std::string::npos)
			{
				p = u.find('/', p + 3);
				u = p == std::string::npos ? "/" : u.substr(p);
			}
			for (const char* f : { "&fmt=json", "fmt=json&", "?fmt=json" })
				if ((p = u.find(f)) != std::string::npos) u.erase(p, strlen(f));
			return u;
		}

		long long ms_since(gate::clock::time_point t)
		{
			return (long long)std::chrono::duration_cast<gate::ms>(gate::clock::now() - t).count();
		}

		response mb_http(const char* method, const std::string& url, const std::string& headers, const std::string& body, bool interactive = false)
		{
			const auto t0 = gate::clock::now();
			const std::string what = std::string(method) + " " + shown_url(url);
			for (int attempt = 1;; ++attempt)
			{
				gate::wait(interactive, attempt > 1);
				const auto start = gate::clock::now();
				response r;
				try
				{
					r = http(method, url, headers, body);
				}
				catch (const std::exception& e)
				{
					log_line(what + " failed: " + e.what());
					throw;
				}
				gate::ms held{ 0 };
				const bool busy = gate::answer(r, held);
				std::string line = what + " -> " + std::to_string(r.status) + " (" + std::to_string(ms_since(start)) + " ms" + (attempt > 1 ? ", attempt " + std::to_string(attempt) : "") + ")";
				if (busy)
				{
					line += ": server busy";
					if (r.has_retry_after) line += ", Retry-After " + std::to_string(r.retry_after) + " s";
					if (!r.rate_who.empty()) line += ", limit " + r.rate_who;
					line += "; all requests wait " + std::to_string(held.count()) + " ms";
				}
				log_line(line);
				if (!busy) return r;
				if (gate::clock::now() - t0 > gate::give_up_after)
				{
					log_line(what + ": gave up after " + std::to_string(ms_since(t0) / 1000) + " s of busy answers");
					return r;
				}
			}
		}

		std::string error_text(const response& r)
		{
			json j = json::parse(r.body, nullptr, false);
			if (j.is_object())
			{
				if (j["error_description"].is_string()) return j["error_description"].get<std::string>();
				if (j["error"].is_string()) return j["error"].get<std::string>();
			}
			return "HTTP " + std::to_string(r.status);
		}

		// Runs task(0..count-1) on up to `workers` threads; the first exception stops the rest and is rethrown.
		void run_parallel(size_t count, const std::function<void(size_t)>& task, size_t workers = 4)
		{
			std::atomic<size_t> next{ 0 };
			std::atomic<bool> failed{ false };
			std::exception_ptr error;
			std::mutex error_mutex;
			auto work = [&]()
				{
					while (!failed)
					{
						const size_t i = next++;
						if (i >= count) return;
						try { task(i); }
						catch (...)
						{
							std::lock_guard<std::mutex> lock(error_mutex);
							if (!error) error = std::current_exception();
							failed = true;
						}
					}
				};
			std::vector<std::thread> threads;
			for (size_t t = 1; t < (std::min)(workers, count); ++t) threads.emplace_back(work);
			work();
			for (auto& t : threads) t.join();
			if (error) std::rethrow_exception(error);
		}

		// ---- OAuth -----------------------------------------------------------

		// What a worker needs, snapshotted on the main thread.
		struct context
		{
			std::string root, client_id, client_secret;
			std::string access, refresh;
			int64_t expiry = 0;
		};

		void client_for(int kind, std::string& id, std::string& secret)
		{
			id = prefs::client_id.get_ptr();
			secret = prefs::client_secret.get_ptr();
			if (id.empty() && has_builtin_client(kind))
			{
				id = kind == server_test ? test_client_id : builtin_client_id;
				secret = kind == server_test ? test_client_secret : builtin_client_secret;
			}
		}

		context make_context()
		{
			context c;
			c.root = root();
			client_for((int)prefs::server.get_value(), c.client_id, c.client_secret);
			c.access = cfg_access_token.get_ptr();
			c.refresh = cfg_refresh_token.get_ptr();
			c.expiry = cfg_token_expiry.get_value();
			return c;
		}

		void save_tokens(const std::string& server, const std::string& access, const std::string& refresh, int64_t expiry, const std::string& user)
		{
			fb2k::inMainThread([=]()
				{
					cfg_token_server = server.c_str();
					cfg_access_token = access.c_str();
					if (!refresh.empty()) cfg_refresh_token = refresh.c_str();
					cfg_token_expiry = expiry;
					if (!user.empty()) cfg_user = user.c_str();
				});
		}

		std::string form(std::initializer_list<std::pair<const char*, std::string>> fields)
		{
			std::string out;
			for (const auto& f : fields)
			{
				if (!out.empty()) out += "&";
				out += f.first;
				out += "=";
				out += url_encode(f.second);
			}
			return out;
		}

		json token_request(const context& c, const std::string& body)
		{
			response r = mb_http("POST", c.root + "/oauth2/token", "Content-Type: application/x-www-form-urlencoded\r\nAccept: application/json\r\n", body, true);
			json j = json::parse(r.body, nullptr, false);
			if (r.status != 200 || !j.is_object() || !j["access_token"].is_string()) throw std::runtime_error("MusicBrainz sign-in: " + error_text(r));
			return j;
		}

		// Guards a context's tokens: sync's workers share one.
		std::mutex token_mutex;

		void refresh_access(context& c)
		{
			if (c.refresh.empty()) throw std::runtime_error("signed out of MusicBrainz; sign in again in the preferences");
			log_line("Renewing the access token");
			json j = token_request(c, form({ { "grant_type", "refresh_token" }, { "refresh_token", c.refresh }, { "client_id", c.client_id }, { "client_secret", c.client_secret } }));
			c.access = j["access_token"].get<std::string>();
			if (j["refresh_token"].is_string()) c.refresh = j["refresh_token"].get<std::string>();
			c.expiry = now_seconds() + (j["expires_in"].is_number_integer() ? j["expires_in"].get<int64_t>() : 3600);
			save_tokens(c.root, c.access, c.refresh, c.expiry, {});
			log_line("Access token renewed, valid for " + std::to_string(c.expiry - now_seconds()) + " s");
		}

		std::string access_token(context& c)
		{
			std::lock_guard<std::mutex> lock(token_mutex);
			if (c.access.empty() || now_seconds() + 60 >= c.expiry) refresh_access(c);
			return c.access;
		}

		// GET/PUT/DELETE on /ws/2; throws on failure, returns the parsed JSON (or null).
		// interactive: a click, which waits for no sync (see the gate).
		json api(context& c, const char* method, const std::string& path, bool interactive = false)
		{
			std::string url = c.root + "/ws/2" + path + (path.find('?') == std::string::npos ? "?" : "&") + "fmt=json";
			for (int attempt = 0;; ++attempt)
			{
				std::string token = access_token(c);
				std::string headers = "Accept: application/json\r\nAuthorization: Bearer " + token + "\r\n";
				response r = mb_http(method, url, headers, {}, interactive);
				if (r.status == 401 && attempt == 0)
				{
					// renew once, however many workers got the 401 with this token
					std::lock_guard<std::mutex> lock(token_mutex);
					if (c.access == token)
					{
						log_line("Access token rejected (401): renewing it");
						c.expiry = 0;
					}
					continue;
				}
				if (r.status < 200 || r.status >= 300) throw std::runtime_error(std::string(method) + " " + shown_url(url) + ": " + error_text(r));
				return json::parse(r.body, nullptr, false);
			}
		}

		// ---- collection store ------------------------------------------------

		class store_t : public cfg_var
		{
		public:
			store_t(const GUID& guid) : cfg_var(guid) {}

			std::vector<collection> snapshot(std::string& root, std::string& user)
			{
				std::lock_guard<std::mutex> lock(m_mutex);
				root = m_root;
				user = m_user;
				return m_list;
			}

			bool synced()
			{
				std::lock_guard<std::mutex> lock(m_mutex);
				return !m_root.empty();
			}

			void replace(std::vector<collection>&& list, const std::string& root, const std::string& user)
			{
				std::lock_guard<std::mutex> lock(m_mutex);
				m_list = std::move(list);
				m_root = root;
				m_user = user;
				reindex();
			}

			void clear()
			{
				std::lock_guard<std::mutex> lock(m_mutex);
				m_list.clear();
				m_root.clear();
				m_user.clear();
				reindex();
			}

			std::string type_of(const std::string& id, std::string* name = nullptr)
			{
				std::lock_guard<std::mutex> lock(m_mutex);
				for (const auto& c : m_list) if (c.id == id) { if (name) *name = c.name; return c.type; }
				return {};
			}

			void add(const std::string& id, const std::vector<item>& items)
			{
				std::lock_guard<std::mutex> lock(m_mutex);
				for (auto& c : m_list)
				{
					if (c.id != id) continue;
					std::set<std::string> have;
					for (const auto& i : c.items) have.insert(i.mbid);
					for (const auto& i : items) if (have.insert(i.mbid).second) c.items.push_back(i);
				}
				reindex();
			}

			void remove(const std::string& id, const std::set<std::string>& mbids)
			{
				std::lock_guard<std::mutex> lock(m_mutex);
				for (auto& c : m_list)
				{
					if (c.id != id) continue;
					c.items.erase(std::remove_if(c.items.begin(), c.items.end(), [&](const item& i) { return mbids.count(i.mbid) > 0; }), c.items.end());
				}
				reindex();
			}

			std::vector<std::string> names_for(const char* recording, const char* release)
			{
				std::vector<std::string> out;
				std::lock_guard<std::mutex> lock(m_mutex);
				std::set<size_t> hits;
				auto look = [&](const char* mbid, const char* type)
				{
					if (!mbid) return;
					auto it = m_index.find(mbid);
					if (it == m_index.end()) return;
					for (size_t i : it->second) if (m_list[i].type == type) hits.insert(i);
				};
				look(recording, "recording");
				look(release, "release");
				std::set<std::string> seen;
				for (size_t i : hits) if (seen.insert(m_list[i].name).second) out.push_back(m_list[i].name);
				return out;
			}

		private:
			void reindex()
			{
				m_index.clear();
				for (size_t i = 0; i < m_list.size(); ++i)
					for (const auto& it : m_list[i].items) m_index[it.mbid].push_back(i);
			}

			void get_data_raw(stream_writer* stream, abort_callback& abort) override
			{
				json j = json::object();
				{
					std::lock_guard<std::mutex> lock(m_mutex);
					j["root"] = m_root;
					j["user"] = m_user;
					json list = json::array();
					for (const auto& c : m_list)
					{
						json items = json::array();
						for (const auto& i : c.items) items.push_back(json::array({ i.mbid, i.title, i.artist, i.group }));
						list.push_back({ { "id", c.id }, { "name", c.name }, { "type", c.type }, { "owner", c.owner }, { "items", items } });
					}
					j["collections"] = list;
				}
				stream->write_string(j.dump(), abort);
			}

			void set_data_raw(stream_reader* stream, t_size, abort_callback& abort) override
			{
				json j = json::parse(stream->read_string(abort).get_ptr(), nullptr, false);
				if (!j.is_object() || !j["collections"].is_array()) return;
				std::vector<collection> list;
				for (auto& c : j["collections"])
				{
					if (!c.is_object() || !c["id"].is_string() || !c["name"].is_string() || !c["type"].is_string()) continue;
					collection out{ c["id"].get<std::string>(), c["name"].get<std::string>(), c["type"].get<std::string>(), {} };
					if (c["owner"].is_string()) out.owner = c["owner"].get<std::string>();
					if (c["items"].is_array())
						for (auto& i : c["items"])
							if (i.is_array() && i.size() >= 3 && i[0].is_string() && i[1].is_string() && i[2].is_string())
								out.items.push_back({ i[0].get<std::string>(), i[1].get<std::string>(), i[2].get<std::string>(), i.size() > 3 && i[3].is_string() ? i[3].get<std::string>() : "" });
					list.push_back(std::move(out));
				}
				replace(std::move(list), j["root"].is_string() ? j["root"].get<std::string>() : "", j["user"].is_string() ? j["user"].get<std::string>() : "");
			}

			std::mutex m_mutex;
			std::vector<collection> m_list;
			std::string m_root, m_user;
			std::unordered_map<std::string, std::vector<size_t>> m_index;
		};

		store_t store(guids::store);

		std::atomic<bool> syncing{ false };
		std::atomic<size_t> sync_pages_done{ 0 }, sync_pages_total{ 0 }; // progress of the running sync
		std::mutex sync_result_mutex;
		std::string sync_result; // the last sync's outcome, for the preferences page

		void set_sync_result(const std::string& text)
		{
			std::lock_guard<std::mutex> lock(sync_result_mutex);
			sync_result = text;
		}

		// ---- views and redraw -------------------------------------------------

		std::vector<HWND> views;

		// Redraw everything showing %mb_collections%. Main thread only.
		void refresh_field()
		{
			metadb_handle_list all;
			library_manager::get()->get_all_items(all);
			metadb_handle_ptr playing;
			if (playback_control::get()->get_now_playing(playing)) all.add_item(playing);
			if (all.get_count()) metadb_io::get()->dispatch_refresh(all);
		}

		void changed()
		{
			fb2k::inMainThread([]()
				{
					refresh_field();
					notify_views();
				});
		}

		// ---- Media Library index ----------------------------------------------

		// Which tracks of the Media Library carry which MBIDs. Built on a worker thread from a list of the
		// library taken on the main thread, then swapped in whole: readers on any thread hold a snapshot.
		struct local_index
		{
			std::unordered_map<std::string, metadb_handle_list> recordings, releases, groups;
		};

		struct local_state
		{
			std::mutex mutex;
			std::shared_ptr<const local_index> index = std::make_shared<local_index>();
			bool dirty = true;    // main thread
			bool building = false; // main thread
		} local;

		std::shared_ptr<const local_index> local_snapshot()
		{
			std::lock_guard<std::mutex> g(local.mutex);
			return local.index;
		}

		// Starts a rebuild when the index is out of date. Main thread; returns at once.
		void ensure_local()
		{
			if (!core_api::is_main_thread() || !local.dirty || local.building) return;
			// Before the Media Library has loaded it lists only part of itself (or nothing), and loading
			// does not report the items as added: build nothing until on_library_initialized marks the
			// index dirty again. Every panel row asks, so say so only once.
			if (!library_manager_v4::get()->is_initialized())
			{
				static bool said = false;
				if (!said) { said = true; log_line("Media Library still loading: the index waits for it"); }
				return;
			}
			local.dirty = false;
			local.building = true;
			auto all = std::make_shared<metadb_handle_list>();
			library_manager::get()->get_all_items(*all);
			std::thread([all]()
				{
					const auto t0 = gate::clock::now();
					auto index = std::make_shared<local_index>();
					// Taggers that title-case every field write MBIDs as "3d399feb-...-B441-..."; MusicBrainz sends lowercase.
					const auto lower = [](const char* r) { std::string s(r); for (auto& c : s) c = (char)tolower((unsigned char)c); return s; };
					for (size_t i = 0; i < all->get_count(); ++i)
					{
						metadb_info_container::ptr info;
						if (!(*all)[i]->get_info_ref(info)) continue;
						if (const char* r = recording_mbid(info->info())) index->recordings[lower(r)].add_item((*all)[i]);
						if (const char* r = release_mbid(info->info())) index->releases[lower(r)].add_item((*all)[i]);
						const char* g = info->info().meta_get("MUSICBRAINZ_RELEASEGROUPID", 0);
						if (!is_uuid(g)) g = info->info().meta_get("MUSICBRAINZ RELEASE GROUP ID", 0);
						if (is_uuid(g)) index->groups[lower(g)].add_item((*all)[i]);
					}
					log_line(std::string("Media Library index: ") + std::to_string(all->get_count()) + " track(s), " + std::to_string(index->recordings.size()) + " recording MBID(s), " + std::to_string(index->releases.size()) + " release MBID(s) (" + std::to_string(ms_since(t0)) + " ms, in the background)");
					fb2k::inMainThread([index]()
						{
							{
								std::lock_guard<std::mutex> g(local.mutex);
								local.index = index;
							}
							local.building = false;
							notify_views();
							ensure_local(); // changed again while building
						});
				}).detach();
		}

		class library_watch : public library_callback_v2
		{
		public:
			void on_library_initialized() override { mark(); }
			void on_items_modified_v2(metadb_handle_list_cref items, metadb_io_callback_v2_data&) override { on_items_modified(items); }
			void on_items_added(metadb_handle_list_cref) override { mark(); }
			void on_items_removed(metadb_handle_list_cref) override { mark(); }
			void on_items_modified(metadb_handle_list_cref) override
			{
				if (!library_callback::is_modified_from_hook()) mark();
			}

		private:
			void mark()
			{
				if (!local.dirty) log_line("Media Library changed: the index will be rebuilt");
				local.dirty = true;
				notify_views();
			}
		};

		FB2K_SERVICE_FACTORY(library_watch);

		FB2K_ON_INIT_STAGE([]()
			{
				if (prefs::sync_startup.get_value() && signed_in()) sync(false);
			}, init_stages::after_ui_init);
	}

	// ---- site --------------------------------------------------------------------

	std::string root_for(int kind, const char* custom)
	{
		switch (kind)
		{
		case server_beta: return "https://beta.musicbrainz.org";
		case server_test: return "https://test.musicbrainz.org";
		case server_custom:
		{
			std::string url = custom ? custom : "";
			while (!url.empty() && (url.back() == '/' || url.back() == ' ')) url.pop_back();
			if (!url.empty() && url.find("://") == std::string::npos) url = "https://" + url;
			if (!url.empty()) return url;
			return "https://musicbrainz.org";
		}
		default: return "https://musicbrainz.org";
		}
	}

	std::string root()
	{
		return root_for((int)prefs::server.get_value(), prefs::custom_url.get_ptr());
	}

	bool has_builtin_client(int kind)
	{
		return kind != server_custom;
	}

	void open_url(const std::string& url)
	{
		ShellExecuteW(nullptr, L"open", wide(url).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
	}

	void open_entity(const char* type, const std::string& mbid)
	{
		open_url(root() + "/" + type + "/" + mbid);
	}

	void popup(const std::string& msg, const char* title)
	{
		std::string t = std::string(component_name) + " - " + title;
		fb2k::inMainThread([msg, t]()
			{
				popup_message::g_show(msg.c_str(), t.c_str());
			});
	}

	// ---- account -------------------------------------------------------------------

	bool signed_in()
	{
		return cfg_refresh_token.get_ptr()[0] != 0 && root() == cfg_token_server.get_ptr();
	}

	std::string user_name()
	{
		return signed_in() ? cfg_user.get_ptr() : "";
	}

	std::string authorize_url()
	{
		std::string id, secret;
		client_for((int)prefs::server.get_value(), id, secret);
		return root() + "/oauth2/authorize?response_type=code&client_id=" + url_encode(id) + "&redirect_uri=" + url_encode(oob_redirect) + "&scope=profile%20collection&access_type=offline";
	}

	void finish_sign_in(const std::string& code_in, std::function<void(const std::string&)> done)
	{
		std::string code = code_in;
		while (!code.empty() && isspace((unsigned char)code.back())) code.pop_back();
		while (!code.empty() && isspace((unsigned char)code.front())) code.erase(code.begin());
		context c = make_context();
		if (c.client_id.empty())
		{
			done("This server needs your own OAuth client ID and secret: register an application on it and enter them above.");
			return;
		}
		log_line("Signing in to " + c.root + " with the pasted code");
		std::thread([c, code, done]() mutable
			{
				std::string error;
				try
				{
					json j = token_request(c, form({ { "grant_type", "authorization_code" }, { "code", code }, { "client_id", c.client_id }, { "client_secret", c.client_secret }, { "redirect_uri", oob_redirect } }));
					std::string access = j["access_token"].get<std::string>();
					std::string refresh = j["refresh_token"].is_string() ? j["refresh_token"].get<std::string>() : "";
					if (refresh.empty()) throw std::runtime_error("MusicBrainz did not return a refresh token");
					int64_t expiry = now_seconds() + (j["expires_in"].is_number_integer() ? j["expires_in"].get<int64_t>() : 3600);

					response r = mb_http("GET", c.root + "/oauth2/userinfo", "Accept: application/json\r\nAuthorization: Bearer " + access + "\r\n", {}, true);
					json u = json::parse(r.body, nullptr, false);
					if (r.status != 200 || !u.is_object() || !u["sub"].is_string()) throw std::runtime_error("could not read the account name: " + error_text(r));
					std::string user = u["sub"].get<std::string>();

					fb2k::inMainThread([c, access, refresh, expiry, user, done]()
						{
							cfg_token_server = c.root.c_str();
							cfg_access_token = access.c_str();
							cfg_refresh_token = refresh.c_str();
							cfg_token_expiry = expiry;
							cfg_user = user.c_str();
							store.clear();
							log_line("Signed in to " + c.root + " as " + user, true);
							done({});
							refresh_field();
							notify_views();
							sync(false);
						});
					return;
				}
				catch (const std::exception& e)
				{
					error = e.what();
				}
				log_line("Sign-in failed: " + error, true);
				fb2k::inMainThread([error, done]() { done(error); });
			}).detach();
	}

	void sign_out()
	{
		log_line("Signed out of " + std::string(cfg_token_server.get_ptr()) + "; the cached collections were cleared", true);
		cfg_access_token = "";
		cfg_refresh_token = "";
		cfg_token_expiry = 0;
		cfg_token_server = "";
		cfg_user = "";
		store.clear();
		refresh_field();
		notify_views();
	}

	// ---- collections -----------------------------------------------------------------

	std::vector<collection> collections()
	{
		std::string r, u;
		auto list = store.snapshot(r, u);
		if (!signed_in() || r != root() || u != user_name()) return {};
		return list;
	}

	bool has_synced()
	{
		return store.synced();
	}

	bool is_syncing()
	{
		return syncing.load();
	}

	std::string sync_progress()
	{
		const size_t total = sync_pages_total.load();
		if (!syncing.load() || total == 0) return {};
		return "page " + std::to_string((std::min)(sync_pages_done.load(), total)) + "/" + std::to_string(total);
	}

	std::string last_sync_result()
	{
		std::lock_guard<std::mutex> lock(sync_result_mutex);
		return sync_result;
	}

	std::vector<std::string> names_for(const char* recording, const char* release)
	{
		return store.names_for(recording, release);
	}

	void sync(bool interactive, bool only_new, const std::string& only_id)
	{
		if (!signed_in())
		{
			if (interactive) popup("Sign in to MusicBrainz first: File > Preferences > Tools > BrainzLink > MusicBrainz.", "collections");
			log_line("Sync skipped: not signed in to " + root());
			return;
		}
		if (syncing.exchange(true))
		{
			if (interactive) popup("A collection sync is already running.", "collections");
			log_line("Sync requested while one is running: ignored");
			return;
		}
		notify_views();
		context c = make_context();
		std::string user = user_name();
		// What a sync of new collections, or of one collection, keeps: the cached collections of this
		// account, by id (all but the one being synced).
		const bool only_one = !only_id.empty();
		std::map<std::string, collection> cached;
		std::string one_name = only_id;
		if (only_new || only_one)
			for (auto& x : collections())
			{
				if (x.id == only_id) one_name = x.name;
				else cached.emplace(x.id, std::move(x));
			}

		log_line(std::string(only_one ? "Sync of \"" + one_name + "\"" : only_new ? "Sync of new collections" : "Sync") + " started: collections of " + user + " on " + c.root + (interactive ? "" : " (in the background)"));
		// Other editors' public collections named in the preferences, by MBID (a link holds one).
		std::vector<std::string> followed_ids;
		{
			static const std::regex uuid_re("[0-9a-fA-F]{8}-[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-[0-9a-fA-F]{12}");
			const std::string text = prefs::followed.get_ptr();
			for (std::sregex_iterator it(text.begin(), text.end(), uuid_re), end; it != end; ++it)
			{
				std::string id = it->str();
				std::transform(id.begin(), id.end(), id.begin(), [](unsigned char ch) { return (char)std::tolower(ch); });
				if (std::find(followed_ids.begin(), followed_ids.end(), id) == followed_ids.end()) followed_ids.push_back(id);
			}
		}
		std::thread([c, user, interactive, only_new, only_id, followed_ids, cached = std::move(cached)]() mutable
			{
				std::string error;
				const auto t0 = gate::clock::now();
				try
				{
					std::vector<collection> list;
					for (int offset = 0;; offset += 100)
					{
						json r = api(c, "GET", "/collection?editor=" + url_encode(user) + "&inc=user-collections&limit=100&offset=" + std::to_string(offset));
						if (!r.is_object() || !r["collections"].is_array()) throw std::runtime_error("unexpected response from MusicBrainz");
						for (auto& x : r["collections"])
						{
							if (!x["id"].is_string() || !x["name"].is_string() || !x["entity-type"].is_string()) continue;
							std::string type = x["entity-type"].get<std::string>();
							if (type != "recording" && type != "release")
							{
								log_line("Skipped " + x["name"].get<std::string>() + ": a collection of " + type + "s (only recordings and releases are supported)");
								continue;
							}
							list.push_back({ x["id"].get<std::string>(), x["name"].get<std::string>(), type, {} });
						}
						if (r["collections"].size() < 100) break;
					}
					for (const auto& id : followed_ids)
					{
						if (std::any_of(list.begin(), list.end(), [&](const collection& x) { return x.id == id; })) continue;
						if (!only_id.empty() && id != only_id && !cached.count(id)) continue;
						try
						{
							json r = api(c, "GET", "/collection/" + id);
							if (!r.is_object() || !r["name"].is_string() || !r["entity-type"].is_string()) throw std::runtime_error("unexpected response");
							const std::string type = r["entity-type"].get<std::string>();
							const std::string name = r["name"].get<std::string>();
							if (type != "recording" && type != "release")
							{
								log_line("Skipped " + name + ": a collection of " + type + "s (only recordings and releases are supported)");
								continue;
							}
							std::string owner = r["editor"].is_string() ? r["editor"].get<std::string>() : "?";
							if (owner == user) owner.clear();
							log_line("Public collection " + name + " of " + (owner.empty() ? user : owner) + " (" + type + ")");
							list.push_back({ id, name, type, {}, owner });
						}
						catch (const std::exception& e)
						{
							log_line("Skipped public collection " + id + ": " + e.what() + " (private, deleted or not on this server?)");
						}
					}

					{
						std::string names;
						for (const auto& x : list) names += (names.empty() ? "" : ", ") + x.name + " (" + x.type + ")";
						log_line("Found " + std::to_string(list.size()) + " recording and release collection(s)" + (names.empty() ? "" : ": " + names));
					}
					// Syncing one collection: the others not synced before stay out, as they were.
					if (!only_id.empty())
					{
						bool found = false;
						std::vector<collection> keep;
						for (auto& x : list)
						{
							if (x.id == only_id) found = true;
							if (x.id == only_id || cached.count(x.id)) keep.push_back(std::move(x));
						}
						if (!found) throw std::runtime_error("the collection is no longer on MusicBrainz");
						list = std::move(keep);
					}

					// Every collection's pages, several at once (the gate paces their starts): first each
					// collection's first page, which gives its size, then the rest.
					struct page
					{
						size_t coll;
						int offset;
						std::vector<item> items;
						size_t total = 0;
					};
					auto fetch = [&c, &list](page& p)
						{
							const collection& coll = list[p.coll];
							const std::string key = coll.type + "s";
							json r = api(c, "GET", "/" + coll.type + "?collection=" + coll.id + "&inc=artist-credits" + (coll.type == "release" ? "+release-groups" : "") + "&limit=100&offset=" + std::to_string(p.offset));
							if (!r.is_object() || !r[key].is_array()) throw std::runtime_error("unexpected response from MusicBrainz for " + coll.name);
							for (auto& x : r[key])
							{
								if (!x["id"].is_string()) continue;
								item it{ x["id"].get<std::string>(), x["title"].is_string() ? x["title"].get<std::string>() : "", "", "" };
								if (x["release-group"].is_object() && x["release-group"]["id"].is_string()) it.group = x["release-group"]["id"].get<std::string>();
								if (x["artist-credit"].is_array())
									for (auto& ac : x["artist-credit"])
									{
										if (ac["name"].is_string()) it.artist += ac["name"].get<std::string>();
										if (ac["joinphrase"].is_string()) it.artist += ac["joinphrase"].get<std::string>();
									}
								p.items.push_back(std::move(it));
							}
							p.total = r[coll.type + "-count"].is_number_integer() ? r[coll.type + "-count"].get<size_t>() : 0;
							++sync_pages_done;
						};
					std::vector<page> first, rest;
					size_t kept = 0;
					for (size_t i = 0; i < list.size(); ++i)
					{
						auto old = cached.find(list[i].id);
						if (old != cached.end())
						{
							list[i].items = std::move(old->second.items);
							++kept;
						}
						else first.push_back({ i, 0 });
					}
					if (only_new || !only_id.empty()) log_line("Kept " + std::to_string(kept) + " synced collection(s), downloading " + std::to_string(first.size()) + (only_id.empty() ? " new one(s)" : ""));
					sync_pages_done = 0;
					sync_pages_total = first.size(); // the first page of each tells how many more there are
					run_parallel(first.size(), [&](size_t i) { fetch(first[i]); });
					for (const auto& p : first)
						log_line(list[p.coll].name + ": " + std::to_string(p.total) + " " + list[p.coll].type + "(s), " + std::to_string((p.total + 99) / 100) + " page(s)");
					for (const auto& p : first)
						for (size_t offset = 100; offset < p.total; offset += 100) rest.push_back({ p.coll, (int)offset });
					sync_pages_total = first.size() + rest.size();
					run_parallel(rest.size(), [&](size_t i) { fetch(rest[i]); });
					for (auto* pages : { &first, &rest })
						for (auto& p : *pages)
							for (auto& it : p.items) list[p.coll].items.push_back(std::move(it));

					size_t n = list.size(), items = 0;
					for (const auto& x : list) items += x.items.size();
					size_t new_items = 0;
					for (const auto& p : first) new_items += p.total;
					// what the popup and the preferences say
					const std::string what = !only_id.empty() && !first.empty()
						? "\"" + list[first[0].coll].name + "\" with " + std::to_string(new_items) + " item(s)"
						: only_new
						? std::to_string(first.size()) + " new collection(s) with " + std::to_string(new_items) + " item(s); " + std::to_string(kept) + " already synced kept as they were"
						: std::to_string(n) + " recording and release collection(s) with " + std::to_string(items) + " item(s)";
					// How much of each collection the Media Library has (the index is main thread only).
					fb2k::inMainThread([list]()
						{
							for (const auto& x : list)
							{
								// Each miss, and each release found only as another edition, is listed to show why.
								size_t have = 0, other = 0;
								std::vector<std::string> lines;
								for (const auto& i : x.items)
								{
									const std::string what = i.mbid + " \"" + i.title + "\" by " + i.artist + (x.type == "release" ? " (release group " + (i.group.empty() ? std::string("unknown") : i.group) + ")" : "");
									if (is_local(x.type, i.mbid)) ++have;
									else if (is_local(x.type, i.mbid, i.group)) { ++have; ++other; lines.push_back("  other edition in the Media Library: " + what); }
									else lines.push_back("  missing: " + what);
								}
								log_line(x.name + ": " + std::to_string(have) + " of " + std::to_string(x.items.size()) + " " + x.type + "(s) in the Media Library" + (other ? " (" + std::to_string(other) + " as another edition)" : ""));
								constexpr size_t max_lines = 100;
								for (size_t k = 0; k < lines.size() && k < max_lines; ++k) log_line(lines[k]);
								if (lines.size() > max_lines) log_line("  ... and " + std::to_string(lines.size() - max_lines) + " more");
							}
						});
					store.replace(std::move(list), c.root, user);
					set_sync_result("Synced " + what + ".");
					log_line("Synced " + std::to_string(n) + " collection(s) with " + std::to_string(items) + " item(s) for " + user + " in " + std::to_string(ms_since(t0) / 1000) + " s", true);
					if (interactive)
					{
						fb2k::inMainThread([what, user]()
							{
								popup_message::g_show(("Synced " + what + " for " + user + ".").c_str(),
									(std::string(component_name) + " - collections").c_str());
							});
					}
				}
				catch (const std::exception& e)
				{
					error = e.what();
				}
				if (!error.empty()) set_sync_result("Sync failed: " + error);
				sync_pages_total = 0;
				syncing = false;
				changed();
				if (!error.empty())
				{
					log_line("Sync failed after " + std::to_string(ms_since(t0) / 1000) + " s: " + error, true);
					if (interactive) popup("Could not sync collections from MusicBrainz: " + error, "sync failed");
				}
			}).detach();
	}

	namespace
	{
		// PUT (add) or DELETE (remove) MBIDs, batched; updates the store on success.
		void change_collection(const std::string& id, const std::vector<item>& items, bool add)
		{
			std::string name;
			std::string type = store.type_of(id, &name);
			if (type.empty() || items.empty()) return;
			context c = make_context();
			log_line(std::string(add ? "Adding " : "Removing ") + std::to_string(items.size()) + " " + type + "(s) " + (add ? "to" : "from") + " \"" + name + "\"");
			std::thread([c, id, name, type, items, add]() mutable
				{
					std::string error;
					size_t done = 0;
					try
					{
						for (size_t i = 0; i < items.size(); i += 100)
						{
							std::vector<item> batch(items.begin() + i, items.begin() + (std::min)(items.size(), i + 100));
							std::string list;
							for (const auto& b : batch) list += (list.empty() ? "" : ";") + b.mbid;
							api(c, add ? "PUT" : "DELETE", "/collection/" + id + "/" + type + "s/" + list + "?client=" + url_encode(std::string("BrainzLink-") + component_version), true);
							if (add) store.add(id, batch);
							else
							{
								std::set<std::string> m;
								for (const auto& b : batch) m.insert(b.mbid);
								store.remove(id, m);
							}
							done += batch.size();
						}
					}
					catch (const std::exception& e)
					{
						error = e.what();
					}
					if (done)
					{
						log_line(std::string(add ? "Added " : "Removed ") + std::to_string(done) + " " + type + "(s) " + (add ? "to" : "from") + " \"" + name + "\"", true);
						changed();
					}
					if (!error.empty())
					{
						log_line("Collection change failed: " + error, true);
						popup(std::string("Could not ") + (add ? "add to" : "remove from") + " the collection \"" + name + "\": " + error, "collection not changed");
					}
				}).detach();
		}

		// The items a collection of this type holds for the tracks: recordings, or their distinct releases.
		std::vector<item> items_of(const std::string& type, metadb_handle_list_cref tracks, size_t& missing)
		{
			std::vector<item> out;
			std::set<std::string> seen;
			missing = 0;
			for (size_t i = 0; i < tracks.get_count(); ++i)
			{
				metadb_info_container::ptr ref;
				if (!tracks[i]->get_info_ref(ref)) { ++missing; continue; }
				const file_info& info = ref->info();
				const bool rec = type == "recording";
				const char* mbid = rec ? recording_mbid(info) : release_mbid(info);
				if (!mbid) { ++missing; continue; }
				if (!seen.insert(mbid).second) continue;
				const char* title = info.meta_get(rec ? "TITLE" : "ALBUM", 0);
				const char* artist = rec ? info.meta_get("ARTIST", 0) : info.meta_get("ALBUM ARTIST", 0);
				if (!artist) artist = info.meta_get("ARTIST", 0);
				out.push_back({ mbid, title ? title : "", artist ? artist : "" });
			}
			return out;
		}
	}

	void add_to(const std::string& id, metadb_handle_list_cref tracks)
	{
		std::string name;
		std::string type = store.type_of(id, &name);
		if (type.empty()) return;
		size_t missing = 0;
		auto items = items_of(type, tracks, missing);
		if (items.empty())
		{
			popup(std::string("None of the tracks has a ") + (type == "recording" ? "MUSICBRAINZ_TRACKID (recording" : "MUSICBRAINZ_ALBUMID (release") + " MBID) tag, so nothing was added to \"" + name + "\".", "collection not changed");
			return;
		}
		if (missing) log_line(std::to_string(missing) + " track(s) skipped: no MBID tag for a " + type + " collection", true);
		change_collection(id, items, true);
	}

	void remove_from(const std::string& id, const std::vector<std::string>& mbids)
	{
		std::vector<item> items;
		for (const auto& m : mbids) items.push_back({ m, {}, {} });
		change_collection(id, items, false);
	}

	void remove_tracks_from(const std::string& id, metadb_handle_list_cref tracks)
	{
		std::string type = store.type_of(id);
		if (type.empty()) return;
		size_t missing = 0;
		std::vector<std::string> mbids;
		for (const auto& i : items_of(type, tracks, missing)) mbids.push_back(i.mbid);
		remove_from(id, mbids);
	}

	void create_collection()
	{
		log_line("Opening the new collection page in the browser");
		open_url(root() + "/collection/create");
	}

	bool follow_collection(const std::string& text)
	{
		static const std::regex uuid_re("[0-9a-fA-F]{8}-[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-[0-9a-fA-F]{12}");
		std::smatch m;
		if (!std::regex_search(text, m, uuid_re)) return false;
		std::string id = m.str();
		std::transform(id.begin(), id.end(), id.begin(), [](unsigned char ch) { return (char)std::tolower(ch); });
		std::string list = prefs::followed.get_ptr();
		if (list.find(id) == std::string::npos) prefs::followed = (list.empty() ? id : list + "\n" + id).c_str();
		log_line("Following public collection " + id);
		sync(true, true);
		return true;
	}

	void unfollow_collection(const std::string& id)
	{
		std::string list = prefs::followed.get_ptr(), out;
		std::istringstream in(list);
		for (std::string line; std::getline(in, line);)
			if (!line.empty() && line.find(id) == std::string::npos) out += (out.empty() ? "" : "\n") + line;
		prefs::followed = out.c_str();
		std::string r, u;
		auto all = store.snapshot(r, u);
		all.erase(std::remove_if(all.begin(), all.end(), [&](const collection& x) { return x.id == id; }), all.end());
		store.replace(std::move(all), r, u);
		log_line("Unfollowed public collection " + id);
		notify_views();
	}

	void delete_collection(const std::string& id)
	{
		log_line("Opening the delete page of collection " + id + " in the browser");
		open_url(root() + "/collection/" + id + "/own_collection/delete");
	}

	// ---- local files -------------------------------------------------------------------

	const char* recording_mbid(const file_info& info)
	{
		const char* mbid = info.meta_get("MUSICBRAINZ_TRACKID", 0);
		if (!is_uuid(mbid)) mbid = info.meta_get("MUSICBRAINZ TRACK ID", 0);
		return is_uuid(mbid) ? mbid : ufid::recording_for(info);
	}

	const char* release_mbid(const file_info& info)
	{
		const char* mbid = info.meta_get("MUSICBRAINZ_ALBUMID", 0);
		if (!is_uuid(mbid)) mbid = info.meta_get("MUSICBRAINZ ALBUM ID", 0);
		return is_uuid(mbid) ? mbid : nullptr;
	}

	// Any thread: what the last built index holds (a main thread call also starts a due rebuild).
	static const metadb_handle_list* find_local(const local_index& index, const std::string& type, const std::string& mbid, const std::string& group)
	{
		auto& map = type == "release" ? index.releases : index.recordings;
		auto it = map.find(mbid);
		if (it != map.end()) return &it->second;
		// The Media Library may hold another edition (release) of the album: that counts as the album.
		if (type == "release" && !group.empty())
			if (auto g = index.groups.find(group); g != index.groups.end()) return &g->second;
		return nullptr;
	}

	metadb_handle_list local_tracks(const std::string& type, const std::string& mbid, const std::string& group)
	{
		ensure_local();
		const auto index = local_snapshot();
		const metadb_handle_list* found = find_local(*index, type, mbid, group);
		if (!found) return {};
		metadb_handle_list out = *found;
		if (out.get_count() > 1) out.sort_by_format("$num(%discnumber%,3)$num(%tracknumber%,4)%path%", nullptr);
		return out;
	}

	bool is_local(const std::string& type, const std::string& mbid, const std::string& group)
	{
		ensure_local();
		return find_local(*local_snapshot(), type, mbid, group) != nullptr;
	}

	void fill_playlist(const collection& c, bool play, const std::string& start_mbid)
	{
		metadb_handle_list out;
		size_t start = SIZE_MAX;
		for (const auto& it : c.items)
		{
			metadb_handle_list t = local_tracks(c.type, it.mbid, it.group);
			if (t.get_count() == 0) continue;
			if (it.mbid == start_mbid) start = out.get_count();
			if (c.type == "recording") out.add_item(t[0]);
			else out.add_items(t);
		}
		if (out.get_count() == 0)
		{
			log_line("\"" + c.name + "\": nothing in the Media Library to put in a playlist");
			popup("Nothing from \"" + c.name + "\" is in the Media Library. Tracks are matched by their MUSICBRAINZ_TRACKID or MUSICBRAINZ_ALBUMID tag.", "collection");
			return;
		}
		auto pm = playlist_manager::get();
		std::string name = "MB: " + c.name;
		size_t idx = pm->find_playlist(name.c_str());
		if (idx == SIZE_MAX) idx = pm->create_playlist(name.c_str(), SIZE_MAX, SIZE_MAX);
		pm->playlist_clear(idx);
		pm->playlist_add_items(idx, out, bit_array_false());
		pm->set_active_playlist(idx);
		log_line("Playlist \"" + name + "\": " + std::to_string(out.get_count()) + " track(s)" + (play ? ", playing" : ""));
		if (!play) return;
		pm->set_playing_playlist(idx);
		if (start != SIZE_MAX) pm->playlist_execute_default_action(idx, start);
		else playback_control::get()->start(playback_control::track_command_default);
	}

	// ---- views -------------------------------------------------------------------------

	void register_view(HWND wnd)
	{
		views.push_back(wnd);
	}

	void unregister_view(HWND wnd)
	{
		views.erase(std::remove(views.begin(), views.end(), wnd), views.end());
	}

	void local_changed()
	{
		local.dirty = true;
		notify_views();
	}

	void notify_views()
	{
		for (HWND w : views) PostMessage(w, WM_MB_CHANGED, 0, 0);
	}

	// ---- %mb_collections% ----------------------------------------------------------------

	class mb_collections_field : public metadb_display_field_provider
	{
	public:
		t_uint32 get_field_count() override { return 1; }
		void get_field_name(t_uint32, pfc::string_base& out) override { out = "mb_collections"; }

		bool process_field(t_uint32, metadb_handle* handle, titleformat_text_out* out) override
		{
			metadb_info_container::ptr info;
			if (!handle->get_info_ref(info)) return false;
			auto names = names_for(recording_mbid(info->info()), release_mbid(info->info()));
			if (names.empty()) return false;
			std::string s;
			for (const auto& n : names) s += (s.empty() ? "" : ", ") + n;
			out->write(titleformat_inputtypes::meta, s.c_str(), SIZE_MAX);
			return true;
		}
	};

	FB2K_SERVICE_FACTORY(mb_collections_field);
}
