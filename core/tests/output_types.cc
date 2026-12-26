#include <gtest/gtest.h>

#include "coral.h"

namespace
{
  struct OutputOnly
  {
    explicit OutputOnly(const int value)
      : value(value)
    {}

    OutputOnly() = delete;

    int value;
  };

  OutputOnly
  make_output(const int &value)
  {
    return OutputOnly(value);
  }

  int
  metadata_output(const int &value)
  {
    return value;
  }

  int
  simple_output(const int &value)
  {
    return value;
  }

  void
  templated_free_function(const int &)
  {}

  struct ExampleOwner
  {
    void
    set(const int &)
    {}
  };

  struct SharedOwner
  {
    void
    set(const int &value)
    {
      this->value = value;
    }

    int value = 0;
  };

  template <int dim>
  struct TemplatedOwner
  {
    void
    set(const int &)
    {}
  };
} // namespace

TEST(OutputType, RegistersValueWithoutConstructor)
{
  coral::NodeObject::register_elementary_type<int>();
  coral::NodeObject::register_output_type<OutputOnly>();

  const auto registry = coral::NodeObject::get_registry();
  const auto entry    = registry.at(coral::detail::hash<OutputOnly>());
  ASSERT_EQ(entry.at("node_type"), "output_only");
  EXPECT_TRUE(entry.at("arguments").empty());
  EXPECT_TRUE(entry.at("inputs").empty());
  EXPECT_TRUE(entry.at("outputs").empty());

  auto value = coral::make_node(coral::detail::hash<OutputOnly>());
  EXPECT_EQ(value->node_type(), coral::NodeType::output_only);
  EXPECT_FALSE(value->ready());
}

TEST(OutputType, FreeFunctionRegistersAndProducesOutputOnlyValue)
{
  coral::NodeObject::register_elementary_type<int>();
  coral::register_function("make_output",
                           std::function<OutputOnly(const int &)>(make_output))
    .input("value");

  auto function = coral::make_node("make_output");
  function->set_arguments({coral::make_node(7)});

  ASSERT_TRUE((*function)());
  EXPECT_EQ(function->get_output(0)->get<OutputOnly>().value, 7);
  EXPECT_EQ(function->get_output(0)->hash(), coral::detail::hash<OutputOnly>());
}

TEST(OutputType, StableOperationIDs)
{
  coral::NodeObject::register_elementary_type<int>();
  const std::function<void(const int &)> sink = templated_free_function;
  coral::register_function("signature_sink", sink).input("value");
  const std::function<int(const int &)> copy = metadata_output;
  coral::register_function("signature_copy", copy).input("value");
  const auto registry = coral::NodeObject::get_registry();
  EXPECT_TRUE(registry.contains("signature_sink"));
  EXPECT_TRUE(registry.contains("signature_copy"));
  auto sink_node = coral::make_node("signature_sink");
  sink_node->set_arguments({coral::make_node(7)});
  ASSERT_TRUE((*sink_node)());
  auto copy_node = coral::make_node("signature_copy");
  EXPECT_THROW(copy_node->set_arguments(
                 {coral::make_node(0), coral::make_node(7)}),
               std::invalid_argument);
  copy_node->set_arguments({coral::make_node(7)});
  ASSERT_TRUE((*copy_node)());
  EXPECT_EQ(copy_node->get_output(0)->get<int>(), 7);
}

TEST(OutputType, OverloadsDeclareIndependentIDs)
{
  coral::NodeObject::register_elementary_type<int>();
  const std::string operation = "overloaded_conversion";
  auto              check     = [&](auto input) {
    using T = decltype(input);
    coral::NodeObject::register_elementary_type<T>();
    const std::function<int(const T &)> callable = [](const T &value) {
      return static_cast<int>(value);
    };
    const auto key = operation + "::" + coral::detail::hash<T>();
    coral::register_function(key, callable)
      .input("value")
      .display_name("Conversion")
      .overload(operation, coral::detail::hash<T>());
    EXPECT_THROW(coral::register_function(key, callable).input("value"),
                 std::invalid_argument);
    const auto registry = coral::NodeObject::get_registry();
    EXPECT_FALSE(registry.contains(operation));
    ASSERT_TRUE(registry.contains(key));
    EXPECT_EQ(registry.at(key).at("overload_group"), operation);
    EXPECT_EQ(registry.at(key).at("variant_name"), coral::detail::hash<T>());
    EXPECT_EQ(registry.at(key).at("method_name"), coral::detail::hash<T>());
    auto function = coral::make_node(key);
    function->set_arguments({coral::make_node(input)});
    ASSERT_TRUE((*function)());
    EXPECT_EQ(function->get_output(0)->template get<int>(),
              static_cast<int>(input));
  };
  check(7);
  check(8.0);
  check(true);
  check(9u);
  // The aggregate suite reserves float for TrivialTypes.Unregistered.
  check(10ll);
  const auto   registry = coral::NodeObject::get_registry();
  unsigned int count    = 0;
  for (const auto &[key, value] : registry.items())
    if (key.find(operation + "::") == 0)
      ++count;
  EXPECT_EQ(count, 5u);
}

TEST(OutputType, PreservesOptionalRegistryMetadata)
{
  coral::NodeObject::register_elementary_type<int>();

  coral::RegistryMetadata metadata;
  metadata.operation    = "metadata_operation";
  metadata.display_name = "Metadata operation";
  metadata.variant_name = "Integer variant";
  metadata.description  = "A test operation with optional metadata.";
  metadata.class_name   = "ExampleClass";
  metadata.method_name  = "example_method";

  coral::register_function("metadata_operation",
                           std::function<int(const int &)>(metadata_output))
    .input("value")
    .metadata(metadata);

  const auto registry_key = "metadata_operation";
  const auto registry     = coral::NodeObject::get_registry();
  const auto entry        = registry.at(registry_key);
  EXPECT_EQ(entry.at("operation"), "metadata_operation");
  EXPECT_EQ(entry.at("display_name"), "Metadata operation");
  EXPECT_EQ(entry.at("variant_name"), "Integer variant");
  EXPECT_EQ(entry.at("description"),
            "A test operation with optional metadata.");
  EXPECT_EQ(entry.at("class_name"), "ExampleClass");
  EXPECT_EQ(entry.at("method_name"), "example_method");
}

TEST(OutputType, OmitsOptionalRegistryMetadataWhenNotProvided)
{
  coral::NodeObject::register_elementary_type<int>();
  coral::register_function("simple_operation",
                           std::function<int(const int &)>(simple_output))
    .input("value")
    .display_name("Simple operation");

  const auto registry_key = "simple_operation";
  const auto registry     = coral::NodeObject::get_registry();
  const auto entry        = registry.at(registry_key);
  EXPECT_FALSE(entry.contains("operation"));
  EXPECT_EQ(entry.at("display_name"), "Simple operation");
  EXPECT_FALSE(entry.contains("variant_name"));
  EXPECT_FALSE(entry.contains("description"));
}

TEST(OutputType, RegistersMethodIdentity)
{
  coral::NodeObject::register_elementary_type<int>();
  coral::NodeObject::register_output_type<ExampleOwner>();

  coral::RegistryMetadata metadata;
  metadata.operation    = "ExampleOwner::set";
  metadata.display_name = "Set";

  coral::register_method("ExampleOwner::set", &ExampleOwner::set)
    .receiver("owner")
    .input("value")
    .metadata(metadata);

  const auto registry = coral::NodeObject::get_registry();
  const auto entry    = registry.at("ExampleOwner::set");
  EXPECT_EQ(entry.at("node_type"), "void_method");
  EXPECT_EQ(entry.at("operation"), "ExampleOwner::set");
  EXPECT_EQ(entry.at("display_name"), "Set");
  EXPECT_EQ(entry.at("class_name"), "ExampleOwner");
  EXPECT_EQ(entry.at("method_name"), "set");
}

TEST(OutputType, RemovesTemplateSpecializationFromMethodOwner)
{
  coral::NodeObject::register_elementary_type<int>();
  coral::NodeObject::register_output_type<TemplatedOwner<2>>();

  coral::register_method("ImmersX::TemplatedOwner<2>::set",
                         &TemplatedOwner<2>::set)
    .receiver("owner")
    .input("value");

  const auto registry = coral::NodeObject::get_registry();
  const auto entry    = registry.at("ImmersX::TemplatedOwner<2>::set");
  EXPECT_EQ(entry.at("class_name"), "ImmersX::TemplatedOwner");
  EXPECT_EQ(entry.at("method_name"), "set");
}

TEST(OutputType, InfersFreeFunctionMethodIdentity)
{
  coral::NodeObject::register_elementary_type<int>();
  coral::register_function("ImmersX::TemplatedOwner<2>::inspect",
                           std::function<void(const int &)>(
                             templated_free_function))
    .input("value");

  const auto registry = coral::NodeObject::get_registry();
  const auto entry    = registry.at("ImmersX::TemplatedOwner<2>::inspect");
  EXPECT_EQ(entry.at("class_name"), "ImmersX::TemplatedOwner");
  EXPECT_EQ(entry.at("method_name"), "inspect");
}

TEST(OutputType, RegistersAndExecutesSharedMethod)
{
  using OwnerHandle = std::shared_ptr<SharedOwner>;

  coral::NodeObject::register_elementary_type<int>();
  coral::detail::set_type_alias<OwnerHandle>("SharedOwnerHandle");
  coral::register_constructor<OwnerHandle>();

  coral::register_shared_method("SharedOwner::set", &SharedOwner::set)
    .receiver("owner")
    .input("value")
    .display_name("Set");

  auto owner_value = std::make_shared<SharedOwner>();
  auto owner       = std::make_shared<OwnerHandle>(owner_value);
  auto method      = coral::make_node("SharedOwner::set");
  method->bind_inputs({{std::make_shared<coral::NodeObject>(owner), 0},
                       {coral::make_node(7), 0}});

  ASSERT_TRUE((*method)());
  EXPECT_EQ(owner_value->value, 7);
}
