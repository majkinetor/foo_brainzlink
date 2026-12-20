#pragma once

namespace lbz
{
	class http_task
	{
	public:
		// count: how many cached listens an import batch holds.
		http_task(listen_type type, json data, size_t count = 0);

		void run();

	private:
		void cache();
		void process_response(json j);

		json m_data;
		listen_type m_listen_type;
		size_t m_count;
	};

	// count: the batch size; smaller while a refused batch is split to find the bad listen.
	void submit_cache(size_t count = cache_max);
	void submit_cache_async();
}
