#include <gtest/gtest.h>

#include "coral_network.h"

namespace
{
  using namespace coral;

  int
  scale(const int value, const int factor)
  {
    return value * factor;
  }

  TEST(FunctionRegistration, DeclareDiscoverAndRun)
  {
    NodeObject::register_elementary_type<int>();
    coral::register_function("math.scale", &scale)
      .display_name("Scale a value")
      .description("Multiply a scalar by a constant factor")
      .input("value", "Value to scale")
      .input("factor", "Multiplication factor")
      .output("result", "Scaled value")
      .category("Mathematics");

    const auto entry = NodeObject::get_registry().at("math.scale");
    EXPECT_EQ(entry.at("display_name"), "Scale a value");
    EXPECT_EQ(entry.at("description"),
              "Multiply a scalar by a constant factor");
    EXPECT_EQ(entry.at("palette_section"), "Mathematics");
    EXPECT_FALSE(entry.contains("category"));
    auto        node  = make_node("math.scale");
    const auto &ports = node->descriptor();
    ASSERT_EQ(ports.inputs.size(), 2u);
    EXPECT_EQ(ports.inputs[0].id, "value");
    EXPECT_EQ(ports.inputs[0].name, "Value to scale");
    EXPECT_EQ(ports.inputs[1].id, "factor");
    EXPECT_EQ(ports.inputs[1].name, "Multiplication factor");
    ASSERT_EQ(ports.outputs.size(), 1u);
    EXPECT_EQ(ports.outputs[0].id, "result");
    EXPECT_EQ(ports.outputs[0].name, "Scaled value");
    EXPECT_EQ(ports.outputs[0].type, detail::hash<int>());

    Network graph;
    auto    operation = graph.add_node(node);
    graph.add_connection(graph.add_node(make_node(7)), operation, 0, 0);
    graph.add_connection(graph.add_node(make_node(6)), operation, 0, 1);
    graph.validate();
    graph.run();
    EXPECT_EQ(node->get_output(0)->get<int>(), 42);
  }

  TEST(FunctionRegistration, TypedPortsAndDirection)
  {
    NodeObject::register_elementary_type<int>();
    register_function("math.answer", [] { return 41; });
    register_function("math.increment", [](int &n) { ++n; }).input("counter");
    register_function("math.identity", [](int n) { return n; })
      .output("self", "Returned value")
      .input("self", "Input value");

    auto source = make_node("math.answer");
    EXPECT_EQ(source->descriptor().outputs.at(0).id, "result");
    (*source)();
    auto increment = make_node("math.increment");
    ASSERT_EQ(increment->n_outputs(), 1u);
    EXPECT_EQ(increment->descriptor().outputs.at(0).passthrough_input, 0u);
    increment->bind_input(0, source->get_output(0));
    (*increment)();
    auto identity = make_node("math.identity");
    EXPECT_EQ(identity->descriptor().inputs.at(0).name, "Input value");
    EXPECT_EQ(identity->descriptor().outputs.at(0).name, "Returned value");
    identity->bind_input(0, increment->get_output(0));
    (*identity)();
    EXPECT_EQ(identity->get_output(0)->get<int>(), 42);
  }

  TEST(FunctionRegistration, IncompleteSignaturesCannotEscape)
  {
    NodeObject::register_elementary_type<int>();
    auto declaration = register_function("incomplete", &scale);
    declaration.input("left");
    EXPECT_THROW(NodeObject::get_registry(), std::runtime_error);
    EXPECT_THROW(make_node("incomplete"), std::runtime_error);
    declaration.input("right");
    EXPECT_NO_THROW(NodeObject::get_registry());
    EXPECT_NO_THROW(make_node("incomplete"));
  }

  TEST(FunctionRegistration, FailedDeclarationsDoNotReserveAnId)
  {
    NodeObject::register_elementary_type<int>();
    const auto source = [] { return 10; };
    const auto sink   = [](int) {};
    struct Unregistered
    {};
    EXPECT_THROW(register_function("retry", [](const Unregistered &) {}),
                 std::runtime_error);
    EXPECT_THROW(register_function("__backend", source), std::invalid_argument);
    EXPECT_THROW(register_function("", source), std::invalid_argument);
    EXPECT_THROW(register_function("retry", std::function<int()>{}),
                 std::invalid_argument);
    EXPECT_THROW(register_function("retry", &scale).input(""),
                 std::invalid_argument);
    EXPECT_THROW(register_function("retry", &scale).input("x").input("x"),
                 std::invalid_argument);
    EXPECT_THROW(register_function("retry", source).input("extra"),
                 std::invalid_argument);
    EXPECT_THROW(register_function("retry", source).output(""),
                 std::invalid_argument);
    EXPECT_THROW(register_function("retry", source).output("x").output("y"),
                 std::invalid_argument);
    EXPECT_THROW(register_function("retry", sink).input("n").output("x"),
                 std::invalid_argument);
    EXPECT_THROW(register_function("retry", source).category(""),
                 std::invalid_argument);
    EXPECT_FALSE(NodeObject::get_registry().contains("retry"));
    EXPECT_THROW(make_node("retry"), std::runtime_error);

    register_function("retry", source);
    EXPECT_THROW(register_function("retry", sink), std::invalid_argument);
    auto original = make_node("retry");
    (*original)();
    EXPECT_EQ(original->get_output(0)->get<int>(), 10);
  }
} // namespace

namespace
{
  struct Counter
  {
    explicit Counter(int n)
      : value(n)
    {}

    int
    add(int n)
    {
      return value += n;
    }

    int
    read() const
    {
      return value;
    }

    int value;
  };

  TEST(Registration, ConstructMutateAndRead)
  {
    NodeObject::register_elementary_type<int>();
    register_constructor<Counter, int>("sample.Counter")
      .input("initial", "Initial count")
      .output("counter", "New counter")
      .category("Counters");
    register_method("sample.add", &Counter::add)
      .receiver("counter", "Current counter")
      .input("amount")
      .output("total", "New count");
    register_method("sample.read", &Counter::read).receiver("counter");

    auto owner   = make_node("sample.Counter");
    auto change  = make_node("sample.add");
    auto inspect = make_node("sample.read");
    ASSERT_EQ(owner->descriptor().outputs.at(0).type, "sample.Counter");
    EXPECT_EQ(owner->descriptor().outputs.at(0).id, "counter");
    EXPECT_EQ(owner->descriptor().inputs.at(0).name, "Initial count");
    EXPECT_EQ(change->descriptor().inputs.at(0).name, "Current counter");
    EXPECT_EQ(change->descriptor().outputs.at(0).passthrough_input, 0u);
    EXPECT_EQ(change->descriptor().outputs.at(1).id, "total");
    EXPECT_EQ(inspect->n_outputs(), 1u);
    Network graph;
    auto    c = graph.add_node(owner);
    auto    a = graph.add_node(change);
    auto    r = graph.add_node(inspect);
    graph.add_connection(graph.add_node(make_node(40)), c, 0, 0);
    graph.add_connection(c, a, 0, 0);
    graph.add_connection(graph.add_node(make_node(2)), a, 0, 1);
    graph.add_connection(a, r, 0, 0);
    graph.validate();
    graph.run();
    EXPECT_EQ(owner, owner->get_output(0));
    EXPECT_EQ(owner, change->get_output(0));
    EXPECT_EQ(change->get_output(1)->get<int>(), 42);
    EXPECT_EQ(inspect->get_output(0)->get<int>(), 42);
    EXPECT_THROW((register_constructor<Counter, int>("another.Counter")),
                 std::invalid_argument);
    EXPECT_EQ(make_node<Counter>()->hash(), "sample.Counter");
  }

  TEST(Registration, ConstSharedReceiver)
  {
    using Handle = std::shared_ptr<Counter>;
    NodeObject::register_elementary_type<int>();
    register_constructor<Handle>("sample.Handle");
    register_shared_method("sample.shared.read", &Counter::read)
      .receiver("handle")
      .output("value");
    auto read   = make_node("sample.shared.read");
    auto handle = make_node<Handle>();
    (*handle)();
    read->bind_input(0, handle);
    EXPECT_THROW((*read)(), std::runtime_error);
    handle->get<Handle>() = std::make_shared<Counter>(42);
    (*read)();
    EXPECT_EQ(read->n_outputs(), 1u);
    EXPECT_EQ(read->get_output(0)->get<int>(), 42);
  }

  TEST(Registration, InvalidDeclarationsDoNotBecomeOperations)
  {
    struct Object
    {
      void
      touch()
      {}
    };
    register_constructor<Object>("sample.Object");
    const auto source = [] {};
    EXPECT_THROW(register_constructor<Object>(""), std::invalid_argument);
    EXPECT_THROW(register_method("bad", &Object::touch).input("obj"),
                 std::invalid_argument);
    EXPECT_THROW(
      register_method("bad", &Object::touch).receiver("obj").receiver("extra"),
      std::invalid_argument);
    EXPECT_THROW(register_function("bad", source).receiver("obj"),
                 std::invalid_argument);
    EXPECT_THROW(register_function("bad", source).overload("group", ""),
                 std::invalid_argument);
    EXPECT_THROW(register_function("bad", source).overload("", "v"),
                 std::invalid_argument);
    EXPECT_THROW(
      register_function("bad", source).overload("g", "a").overload("g", "b"),
      std::invalid_argument);
    EXPECT_FALSE(NodeObject::get_registry().contains("bad"));
    auto pending = register_method("sample.touch", &Object::touch);
    EXPECT_THROW(make_node("sample.touch"), std::runtime_error);
    pending.receiver("object");
    EXPECT_NO_THROW(NodeObject::get_registry());
  }
} // namespace
