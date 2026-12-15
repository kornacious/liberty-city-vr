#pragma once

#include <algorithm>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <mutex>
#include <thread>
#include <vector>

// Multi-worker async I/O queue (2-4 workers by default). Every queue/channel
// transition and completion predicate uses the same mutex. Completion before
// Sync starts is remembered by pending=false; completion during Sync cannot
// miss its waiter. Each channel executes at most one in-flight read at a time.
namespace queststream {
class Queue {
public:
	enum { Idle = 0, Accepted = 1, Reading = 0xff, Error = 0xfe, Waiting = 0xfa };
	using Reader = bool (*)(int, void *, std::size_t, std::uint64_t, void *);
	Queue() = default;
	Queue(const Queue &) = delete;
	Queue &operator=(const Queue &) = delete;
	~Queue() { Stop(); }

	static int DefaultWorkerCount()
	{
#ifdef __ANDROID__
		return 2;
#else
		const unsigned hw = std::thread::hardware_concurrency();
		if(hw <= 2u) return 2;
		return static_cast<int>((std::min)(4u, (std::max)(2u, hw / 2u)));
#endif
	}

	void Start(int count, Reader reader, void *context = nullptr, int workerCount = 0)
	{
		Stop();
		channels.resize(count);
		read = reader;
		readContext = context;
		stopping = false;
		const int numWorkers = workerCount > 0
			? std::clamp(workerCount, 1, 8)
			: DefaultWorkerCount();
		workers.reserve(static_cast<size_t>(numWorkers));
		for(int i = 0; i < numWorkers; ++i)
			workers.emplace_back(&Queue::Run, this);
	}

	int WorkerCount() const
	{
		return static_cast<int>(workers.size());
	}

	void Stop()
	{
		{
			std::lock_guard<std::mutex> lock(mutex);
			stopping = true;
		}
		work.notify_all();
		for(auto &w : workers){
			if(w.joinable()) w.join();
		}
		workers.clear();
		// All workers drain pending requests before exiting, so buffers and
		// image descriptors can safely be released after Stop returns.
		channels.clear();
		requests.clear();
	}

	int Submit(int index, int fd, void *buffer, std::uint64_t offset, std::size_t bytes)
	{
		std::unique_lock<std::mutex> lock(mutex);
		auto &channel = channels.at(index);
		if(channel.pending && channel.fd == fd && channel.offset == offset &&
		   channel.bytes >= bytes && channel.buffer == buffer)
			return Accepted;
		// Replacement/flush must not let an old read keep writing into a
		// buffer after the caller reuses it. No asynchronous signal cancellation.
		done.wait(lock, [&] { return !channel.pending; });
		if(stopping) return Error;
		channel.fd = fd;
		channel.buffer = buffer;
		channel.offset = offset;
		channel.bytes = bytes;
		channel.status = Idle;
		channel.pending = true;
		requests.push_back(index);
		work.notify_one();
		return Accepted;
	}

	int Status(int index)
	{
		std::lock_guard<std::mutex> lock(mutex);
		auto &channel = channels.at(index);
		if(channel.pending) return channel.reading ? Reading : Waiting;
		const int status = channel.status;
		channel.status = Idle;
		return status;
	}

	int Sync(int index, bool discard = false)
	{
		std::unique_lock<std::mutex> lock(mutex);
		auto &channel = channels.at(index);
		done.wait(lock, [&] { return !channel.pending; });
		if(discard) channel.status = Idle;
		return channel.status;
	}

private:
	struct Channel {
		int fd = -1;
		void *buffer = nullptr;
		std::uint64_t offset = 0;
		std::size_t bytes = 0;
		int status = Idle;
		bool pending = false;
		bool reading = false;
	};
	void Run()
	{
		std::unique_lock<std::mutex> lock(mutex);
		for(;;){
			work.wait(lock, [&] { return stopping || !requests.empty(); });
			if(requests.empty()) return;
			const int index = requests.front();
			requests.pop_front();
			auto &channel = channels[index];
			channel.reading = true;
			const Channel request = channel;
			lock.unlock();
			const bool success = read(request.fd, request.buffer, request.bytes,
			                          request.offset, readContext);
			lock.lock();
			channel.status = success ? Idle : Error;
			channel.reading = false;
			channel.pending = false;
			done.notify_all();
		}
	}
	std::mutex mutex;
	std::condition_variable work, done;
	std::vector<Channel> channels;
	std::deque<int> requests;
	std::vector<std::thread> workers;
	Reader read = nullptr;
	void *readContext = nullptr;
	bool stopping = true;
};
} // namespace queststream
