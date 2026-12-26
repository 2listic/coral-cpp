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
  using namespace coral;
  NodeObject::register_elementary_type<int>();
  RegistryMetadata factory{"twice", "Double the input"};
  factory.port_labels = {{"result", "Doubled measurement"}};
  NodeObject::register_function(&contract::twice, {"twice", "input"}, factory);
  NodeObject::register_base<contract::Result, contract::Measurement>();
  NodeObject::register_function(&contract::check,
                                {"check", "value"},
                                {"check"});
  return 0;
}

CORAL_PLUGIN_EXPORT void
coral_unload_plugin()
{}
