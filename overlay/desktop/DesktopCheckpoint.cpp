#include <atomic>

namespace platform {
namespace {
std::atomic<const char*> gDesktopCheckpoint{"startup"};
}

void setCheckpoint(const char *label) {
    gDesktopCheckpoint.store(label, std::memory_order_relaxed);
}

std::atomic<const char*> *checkpointAddress() {
    return &gDesktopCheckpoint;
}
}
