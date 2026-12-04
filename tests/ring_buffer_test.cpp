#include "audio/RingBuffer.h"

#include <atomic>
#include <cstddef>
#include <thread>
#include <vector>

namespace {

bool testCapacityAndOverwrite() {
  RingBuffer empty(0);
  empty.push(1.0F);
  float sample{};
  if (empty.capacity() != 0 || empty.size() != 0 || empty.overflowCount() != 0 || empty.pop(sample) ||
      !empty.snapshot().empty() || !empty.readRecentWindow(4).empty()) {
    return false;
  }

  RingBuffer single(1);
  single.push(1.0F);
  single.push(2.0F);
  if (single.capacity() != 1 || single.overflowCount() != 1 || single.snapshot() != std::vector<float>{2.0F}) {
    return false;
  }

  RingBuffer buffer(3);
  if (buffer.pop(sample) || buffer.size() != 0 || !buffer.snapshot().empty()) {
    return false;
  }
  buffer.push(1.0F);
  buffer.push(2.0F);
  buffer.push(3.0F);
  if (buffer.size() != 3 || buffer.overflowCount() != 0 || buffer.snapshot() != std::vector<float>{1.0F, 2.0F, 3.0F}) {
    return false;
  }
  buffer.push(4.0F);
  buffer.push(5.0F);
  return buffer.overflowCount() == 2 && buffer.snapshot() == std::vector<float>{3.0F, 4.0F, 5.0F} &&
         buffer.readRecentWindow(2) == std::vector<float>{4.0F, 5.0F} &&
         buffer.readRecentWindow(8) == std::vector<float>{3.0F, 4.0F, 5.0F};
}

bool testPopAndWindowSemantics() {
  RingBuffer buffer(3);
  buffer.push(1.0F);
  buffer.push(2.0F);
  buffer.push(3.0F);
  float sample{};
  if (buffer.readRecentWindow(2) != std::vector<float>{2.0F, 3.0F} || !buffer.pop(sample) || sample != 1.0F) {
    return false;
  }
  if (!buffer.pop(sample) || sample != 2.0F || buffer.snapshot() != std::vector<float>{3.0F}) {
    return false;
  }
  return buffer.pop(sample) && sample == 3.0F && !buffer.pop(sample) && buffer.size() == 0;
}

bool testConcurrentProducerConsumer() {
  constexpr std::size_t sample_count = 20000;
  RingBuffer buffer(128);
  std::atomic<bool> producer_done{false};
  std::vector<float> consumed;
  std::thread producer([&buffer, &producer_done]() {
    for (std::size_t index = 0; index < sample_count; ++index) {
      buffer.push(static_cast<float>(index));
    }
    producer_done.store(true, std::memory_order_release);
  });
  std::thread consumer([&buffer, &producer_done, &consumed]() {
    float sample{};
    while (!producer_done.load(std::memory_order_acquire) || buffer.size() > 0) {
      if (buffer.pop(sample)) {
        consumed.push_back(sample);
      }
    }
  });
  producer.join();
  consumer.join();

  for (std::size_t index = 0; index < consumed.size(); ++index) {
    if (consumed[index] < 0.0F || consumed[index] >= static_cast<float>(sample_count) ||
        (index > 0 && consumed[index] <= consumed[index - 1])) {
      return false;
    }
  }
  return buffer.size() == 0;
}

} // namespace

int main() {
  return testCapacityAndOverwrite() && testPopAndWindowSemantics() && testConcurrentProducerConsumer() ? 0 : 1;
}
