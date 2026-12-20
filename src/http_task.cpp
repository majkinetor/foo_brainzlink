#include "stdafx.h"
#include "http_task.h"
#include <mutex>

namespace lbz
{
	namespace
	{
		// The user token ListenBrainz refused (HTTP 401): the cache is not retried with it.
		std::mutex bad_token_mutex;
		std::string bad_token;

		bool token_refused()
		{
			std::lock_guard<std::mutex> lock(bad_token_mutex);
			return !bad_token.empty() && bad_token == prefs::str_user_token.get_ptr();
		}

		void refuse_token(const std::string& error)
		{
			const std::string token = prefs::str_user_token.get_ptr();
			{
				std::lock_guard<std::mutex> lock(bad_token_mutex);
				if (bad_token == token) return; // told once per token
				bad_token = token;
			}
			const std::string text = "ListenBrainz refused the user token (" + (error.empty() ? std::string("HTTP 401") : error) + ").\n\n"
				"Check it in File > Preferences > Tools > BrainzLink. Listens are kept in the cache and sent once the token works.";
			spam(text.c_str());
			fb2k::inMainThread([text]() { popup_message::g_show(text.c_str(), (std::string(component_name) + " - user token").c_str()); });
		}
	}

	std::string dump_json(const json& j)
	{
		// Invalid UTF-8 from any tag becomes U+FFFD instead of an exception.
		return j.dump(-1, ' ', false, json::error_handler_t::replace);
	}

	http_task::http_task(listen_type type, json data, size_t count) : m_data(data), m_listen_type(type), m_count(count) {}

	void http_task::cache()
	{
		prefs::cache.add(m_data["payload"][0]);
		spam(PFC_string_formatter() << "The cache now contains " << prefs::cache.size() << " listen(s)");
	}

	void http_task::process_response(json j)
	{
		auto status = j["status"];
		auto code = j["code"];
		auto error = j["error"];
		const std::string message = error.is_string() ? error.get<std::string>() : std::string();
		const bool ok = status.is_string() && status.get_ref<const std::string&>() == "ok";
		const size_t n = code.is_number_unsigned() ? code.get<size_t>() : 0;
		const bool bad = n == 400U;
		const bool unauthorized = n == 401U || n == 403U;

		if (m_listen_type == listen_type::single)
		{
			if (ok)
			{
				spam("Listen submitted OK!");
				submit_cache();
			}
			else if (bad)
			{
				spam(("ListenBrainz refused the listen as malformed; it is dropped: " + (message.empty() ? dump_json(j) : message)).c_str());
			}
			else
			{
				if (unauthorized) refuse_token(message);
				else spam((message.empty() ? dump_json(j) : message).c_str());
				cache();
			}
		}
		else if (m_listen_type == listen_type::import)
		{
			listen_cache* cache = &prefs::cache;
			if (ok)
			{
				spam("Cached listens submitted OK!");
				cache->drop(m_count);
				if (!cache->empty()) submit_cache();
			}
			else if (bad)
			{
				// One malformed listen fails the whole batch: halve it until the bad listen is alone, drop
				// only that one, and send the rest.
				spam(("ListenBrainz refused " + std::to_string(m_count) + " cached listen(s) as malformed: " + (message.empty() ? dump_json(j) : message)).c_str());
				if (m_count <= 1)
				{
					json batch = cache->get_batch(1);
					spam(("Dropped from the cache: " + (batch.empty() ? std::string("?") : dump_json(batch[0]))).c_str());
					cache->drop(1);
					if (!cache->empty()) submit_cache();
				}
				else submit_cache(m_count / 2);
			}
			else
			{
				if (unauthorized) refuse_token(message);
				else spam(("The cache was not sent: " + (message.empty() ? dump_json(j) : message)).c_str());
			}
		}
	}

	void http_task::run()
	{
		pfc::string8_fast buffer;
		try
		{
			std::string str = dump_json(m_data);

			http_request_post_v2::ptr request;
			http_client::get()->create_request("POST")->cast(request);
			request->add_header("Authorization", PFC_string_formatter() << "Token " << prefs::str_user_token);
			request->set_post_data(reinterpret_cast<const void*>(str.c_str()), str.length(), "application/json");

			auto response = request->run_ex((get_api_root() + "/submit-listens").c_str(), fb2k::noAbort);
			response->read_string_raw(buffer, fb2k::noAbort);

			json j = json::parse(buffer.get_ptr(), nullptr, false);
			if (j.is_object())
			{
				process_response(j);
				return;
			}

			http_reply::ptr ptr;
			if (response->cast(ptr))
			{
				ptr->get_status(buffer);
			}
		}
		catch (const std::exception& e)
		{
			buffer = e.what();
		}

		if (m_listen_type != listen_type::playing_now)
		{
			spam(buffer);
			if (m_listen_type == listen_type::single) cache();
		}
	}

	void submit_cache(size_t count)
	{
		listen_cache* cache = &prefs::cache;
		if (cache->empty() || token_refused()) return;
		json batch = cache->get_batch(count);

		json j;
		j["listen_type"] = "import";
		j["payload"] = batch;

		spam(PFC_string_formatter() << "Now submitting " << batch.size() << " listen(s) from the cache.");

		http_task task(listen_type::import, j, batch.size());
		task.run();
	}

	void submit_cache_async()
	{
		auto t = std::thread([=]()
			{
				submit_cache();
			});
		t.detach();
	}
}
