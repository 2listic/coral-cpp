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

  struct Multiplier
  {
    explicit Multiplier(const int factor)
      : factor(factor)
    {}

    Result
    apply(const int input) const
    {
      return Result(factor * input);
    }

    const int factor;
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

  coral::register_constructor<contract::Multiplier, int>("math.Multiplier")
    .display_name("Create multiplier")
    .description("Store a fixed integer factor")
    .input("factor", "Fixed factor")
    .output("multiplier", "Configured multiplier")
    .category("Mathematics");

  coral::register_method("math.apply", &contract::Multiplier::apply)
    .receiver("multiplier", "Configured multiplier")
    .input("input", "Value to multiply")
    .output("measurement", "Scaled measurement")
    .display_name("Measure")
    .description("Multiply the input by the stored factor")
    .category("Mathematics")
    .overload("Measure", "Configured factor");

  coral::register_function("twice", &contract::twice)
    .display_name("Measure")
    .category("Mathematics")
    .overload("Measure", "Double")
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
