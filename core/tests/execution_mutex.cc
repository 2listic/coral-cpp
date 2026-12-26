#include <gtest/gtest.h>

#include <chrono>
#include <future>

#include "coral.h"

namespace
{
  using namespace coral;
  using namespace std::chrono_literals;

  TEST(ExecutionMutex, RegistrationIsPrivateAndRejectsAmbiguousNames)
  {
    auto       declaration = register_function("mutex.private", [] {});
    const auto before      = NodeObject::get_registry();
    declaration.mutex("test.resource");
    EXPECT_EQ(NodeObject::get_registry(), before);

    EXPECT_THROW(register_function("mutex.empty", [] {}).mutex(""),
                 std::invalid_argument);
    EXPECT_THROW(register_function("mutex.duplicate", [] {})
                   .mutex("test.first")
                   .mutex("test.second"),
                 std::invalid_argument);
    EXPECT_EQ(NodeObject::get_registry(), before);
  }

  TEST(ExecutionMutex, OnlyCompetingExecutorsWait)
  {
    // Hold one resource until the test releases it. Bound the wait so a
    // regression that locks unrelated nodes cannot hang the suite.
    std::promise<void> entered, release;
    register_function("mutex.hold", [&] {
      entered.set_value();
      if (release.get_future().wait_for(10s) != std::future_status::ready)
        throw std::runtime_error("Timed out waiting for release");
    }).mutex("test.device");
    register_function("mutex.wait", [] {}).mutex("test.device");
    register_function("mutex.other", [] {}).mutex("test.other");
    register_function("mutex.free", [] {});

    const auto holder    = make_node("mutex.hold");
    const auto waiter    = make_node("mutex.wait");
    const auto other     = make_node("mutex.other");
    const auto free_node = make_node("mutex.free");
    auto       running   = std::async(std::launch::async, [&] { (*holder)(); });
    ASSERT_EQ(entered.get_future().wait_for(5s), std::future_status::ready);

    std::promise<void> attempting;
    auto               competing = std::async(std::launch::async, [&] {
      attempting.set_value();
      (*waiter)();
    });
    attempting.get_future().wait();
    EXPECT_TRUE((*other)());
    EXPECT_TRUE((*free_node)());
    EXPECT_EQ(competing.wait_for(100ms), std::future_status::timeout);
    release.set_value();
    EXPECT_NO_THROW(running.get());
    EXPECT_NO_THROW(competing.get());
  }

  struct Device
  {
    void
    fail() const
    {
      throw std::runtime_error("Device failure");
    }
  };

  TEST(ExecutionMutex, ReentrantCallsReleaseOnException)
  {
    register_constructor<Device>("mutex.device").mutex("test.nested");
    register_method("mutex.fail", &Device::fail)
      .receiver("device")
      .mutex("test.nested");
    auto device = make_node("mutex.device");
    auto method = make_node("mutex.fail");
    method->bind_input(0, device);
    register_function("mutex.outer", [device, method] {
      (*device)();
      (*method)();
    }).mutex("test.nested");

    auto outer = make_node("mutex.outer");
    EXPECT_THROW((*outer)(), std::runtime_error);
    // A recursive lock leaked by any of the three calls would block a
    // different thread, even though the original thread could reenter.
    auto retry = std::async(std::launch::async, [&] { return (*device)(); });
    EXPECT_TRUE(retry.get());
  }
} // namespace
