#include "coral.h"
#include "coral_plugin.h"

namespace contract
{
  struct Measurement
  {
    int value;
  };

  struct Result : Measurement
  {
    explicit Result(const int value)
      : Measurement{value}
    {}
    Result(const Result &) = delete;
    Result(Result &&)      = delete;
  };

  int
  scale(const int value, const int factor)
  {
    return value * factor;
  }

  Result
  twice(const int &input)
  {
    return Result(2 * input);
  }

  void
  check(const Measurement &measurement)
  {
    if (measurement.value != 42)
      throw std::runtime_error("Expected a measurement of 42.");
  }
} // namespace contract

CORAL_PLUGIN_EXPORT const char *
coral_plugin_name()
{
  return "contract";
}

CORAL_PLUGIN_EXPORT int
coral_load_plugin(const char *, const CoralLogger *)
{
  using contract::scale;
  coral::NodeObject::register_elementary_type<int>();
  coral::register_function("math.scale", &scale)
    .display_name("Scale a value")
    .description("Multiply a scalar by a constant factor")
    .input("value", "Value to scale")
    .input("factor", "Multiplication factor")
    .output("result", "Scaled value")
    .category("Mathematics");

  coral::register_function("twice", &contract::twice)
    .description("Double the input")
    .input("input")
    .output("result", "Doubled measurement");
  coral::NodeObject::register_base<contract::Result, contract::Measurement>();
  coral::register_function("check", &contract::check).input("value");
  return 0;
}

CORAL_PLUGIN_EXPORT void
coral_unload_plugin()
{}
