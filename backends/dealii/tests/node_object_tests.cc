#include <deal.II/base/point.h>

#include <deal.II/fe/fe_q.h>

#include <deal.II/grid/tria.h>

#include <gtest/gtest.h>

#include <fstream>

#include "coral.h"
#include "test_utils.h"

using namespace dealii;
using namespace coral;

TEST(NodeObject, ElementaryTypeInt)
{
  NodeObject::register_elementary_type<int>();
  NodeObjectPtr obj = make_node(42);
  ASSERT_TRUE(obj->ready());
  ASSERT_EQ(42, obj->get<int>());
  ASSERT_EQ("42", obj->to_string());
}

TEST(NodeObject, TypePoint)
{
  using type = Point<2>;
  coral::register_constructor<type>();
  NodeObjectPtr obj = make_node(type(0.0, 1.0));
  ASSERT_TRUE(obj->ready());
  ASSERT_EQ(type(0.0, 1.0), obj->get<type>());
  // No to_string for non-elementary types
}

TEST(NodeObject, TriviallyConstructibleType)
{
  using type = Triangulation<2>;
  coral::register_constructor<type>();
  NodeObjectPtr obj = make_node<type>();
  (*obj)();
  ASSERT_TRUE(obj->ready());
}

TEST(NodeObject, NonTriviallyConstructibleType)
{
  coral_test::ScopedTestOutputDir output_dir(
    "NodeObject_NonTriviallyConstructibleType");

  using type = FE_Q<2>;
  NodeObject::register_elementary_type<int>();
  coral::register_constructor<type, int>().input("degree");
  NodeObjectPtr fe     = make_node<type>(1);
  NodeObjectPtr degree = make_node(1);
  fe->set_arguments({degree});
  (*fe)();
  ASSERT_TRUE(fe->ready());

  // Dump the json to a file
  std::ofstream ofs(output_dir.path() / "fe_q.json");
  json          j = fe;
  ofs << j.dump(2);
  ofs.close();
}

TEST(NodeObject, AbstractType)
{
  struct Base
  {};
  struct Derived : Base
  {};
  NodeObject::register_abstract_type<Base>();
  coral::register_constructor<Derived>();
  NodeObject::register_base<Derived, Base>();
  NodeObjectPtr obj = make_node<Derived>();
  (*obj)();
  ASSERT_TRUE(obj->ready());
}

// Test for void method registration
struct MyClass
{
  void
  set_value(int v)
  {
    value = v;
  }
  int
  add_value(int v)
  {
    value += v;
    return value;
  }
  int value = 1;
};

TEST(NodeObject, VoidMethodRegistration)
{
  coral::register_constructor<MyClass>();
  coral::register_constructor<int>();
  coral::register_method("set_value", &MyClass::set_value)
    .receiver("my_class")
    .input("value");

  coral::NodeObjectPtr obj = coral::make_node(MyClass());
  coral::NodeObjectPtr fun = coral::make_node("set_value");
  coral::NodeObjectPtr arg = coral::make_node(42);

  ASSERT_EQ(obj->get<MyClass>().value, 1)
    << "The initial value of MyClass should be 1";

  // Check that arguments are set ready
  ASSERT_TRUE(arg->ready());
  ASSERT_TRUE(obj->ready());

  fun->set_arguments({obj, arg});
  (*fun)();
  ASSERT_EQ(obj->get<MyClass>().value, 42);
}

TEST(NodeObject, NonVoidMethodRegistration)
{
  coral::register_constructor<MyClass>();
  coral::register_constructor<int>();
  coral::register_method("add_value", &MyClass::add_value)
    .receiver("my_class")
    .input("value");

  coral::NodeObjectPtr obj = coral::make_node(MyClass());
  coral::NodeObjectPtr fun = coral::make_node("add_value");
  coral::NodeObjectPtr out = fun->get_output(1);
  coral::NodeObjectPtr arg = coral::make_node(42);

  fun->set_arguments({obj, arg});
  (*fun)();
  ASSERT_EQ(obj->get<MyClass>().value, 43);
  ASSERT_EQ(out->get<int>(), 43)
    << "The output node should have the value 43 after adding 42";
}

TEST(NodeObject, FunctionRegistration)
{
  auto my_function = [](int a, int b) { return a + b; };

  coral::register_constructor<int>();
  coral::register_function("my_function", my_function).input("a").input("b");

  NodeObjectPtr obj = coral::make_node("my_function");

  // Check number of inputs and outputs
  ASSERT_EQ(obj->n_inputs(), 2);
  ASSERT_EQ(obj->n_outputs(), 1);

  // Check output type
  ASSERT_EQ(obj->type_name(), "std::function<int(int, int)>");
}

TEST(NodeObject, LambdaNoInputIntOutput)
{
  auto guide = []() -> int { return 42; };

  NodeObject::register_elementary_type<int>();
  coral::register_function("life_the_universe_everything", guide);

  NodeObjectPtr fun = coral::make_node("life_the_universe_everything");
  NodeObjectPtr out = fun->get_output(0);

  ASSERT_EQ(fun->n_inputs(), 0);
  ASSERT_EQ(fun->n_outputs(), 1);

  fun->set_arguments({});
  (*fun)();
  ASSERT_TRUE(out->ready());
  ASSERT_EQ(out->get<int>(), 42);
}

struct FiniteElementSpace
{
  explicit FiniteElementSpace(int degree, int components = 1)
    : degree(degree)
    , components(components)
  {}

  int degree;
  int components;
};

TEST(NodeObject, NonDefaultFunctionOutputAndOverloads)
{
  NodeObject::register_elementary_type<int>();
  coral::register_constructor<FiniteElementSpace, int>().input("degree");

  auto make_space_1 = [](int degree) { return FiniteElementSpace(degree); };
  auto make_space_2 = [](int degree, int components) {
    return FiniteElementSpace(degree, components);
  };

  coral::register_function("space.scalar", make_space_1)
    .input("degree")
    .overload("Finite element space", "Scalar");
  coral::register_function("space.vector", make_space_2)
    .input("degree")
    .input("components")
    .overload("Finite element space", "Vector");

  auto space_1 = make_node("space.scalar");
  auto space_2 = make_node("space.vector");

  ASSERT_NE(space_1->hash(), space_2->hash());
  ASSERT_EQ(space_1->n_arguments(), 2u);
  ASSERT_EQ(space_1->n_inputs(), 1u);
  ASSERT_EQ(space_1->n_outputs(), 1u);
  ASSERT_NE(space_1->get_output(0), space_1);
  ASSERT_FALSE(space_1->get_output(0)->ready());

  space_1->bind_input(0, make_node(2));
  (*space_1)();
  ASSERT_EQ(space_1->get_output(0)->get<FiniteElementSpace>().degree, 2);
  ASSERT_EQ(space_1->get_output(0)->get<FiniteElementSpace>().components, 1);

  auto consume_space = [](const FiniteElementSpace &space) {
    return space.degree + space.components;
  };
  coral::register_function("consume_space", consume_space).input("space");
  auto consumer = make_node("consume_space");
  consumer->bind_input(0, space_1->get_output(0));
  (*consumer)();
  ASSERT_EQ(consumer->get_output(0)->get<int>(), 3);

  space_2->bind_inputs({{make_node(3), 0}, {make_node(4), 0}});
  (*space_2)();
  ASSERT_EQ(space_2->get_output(0)->get<FiniteElementSpace>().degree, 3);
  ASSERT_EQ(space_2->get_output(0)->get<FiniteElementSpace>().components, 4);

  const auto registry = NodeObject::get_registry();
  ASSERT_TRUE(registry.contains(space_1->hash()));
  ASSERT_TRUE(registry.contains(space_2->hash()));
  const auto &scalar = registry.at(space_1->hash());
  const auto &vector = registry.at(space_2->hash());
  EXPECT_EQ(scalar.at("overload_group"), "Finite element space");
  EXPECT_EQ(vector.at("overload_group"), scalar.at("overload_group"));
  EXPECT_EQ(scalar.at("variant_name"), "Scalar");
  EXPECT_EQ(vector.at("variant_name"), "Vector");
}

TEST(NodeObject, ResultsBelongToTheirProducer)
{
  NodeObject::register_elementary_type<int>();
  coral::register_function("next", [](int a) { return a + 1; }).input("a");
  auto fun    = make_node("next");
  auto output = fun->get_output(0);
  EXPECT_THROW(fun->set_arguments({make_node(0), make_node(2)}),
               std::invalid_argument);
  fun->set_arguments({make_node(2)});
  (*fun)();
  EXPECT_EQ(output->get<int>(), 3);
  EXPECT_THROW(fun->get<int>(), std::runtime_error);
}

TEST(NodeObject, InputBindingErrors)
{
  NodeObject::register_elementary_type<int>();

  auto add = [](int a, int b) { return a + b; };
  coral::register_function("add", add).input("a").input("b");
  NodeObjectPtr fun = make_node("add");

  ASSERT_GT(fun->n_inputs(), 0u);
  EXPECT_THROW(fun->bind_input(fun->n_inputs(), make_node(1)),
               std::runtime_error);
  EXPECT_THROW(fun->bind_input(0, nullptr), std::runtime_error);
}

TEST(NodeObject, InputBindingWorks)
{
  NodeObject::register_elementary_type<int>();

  auto consume = [](int a, int b) {
    (void)a;
    (void)b;
  };
  coral::register_function("consume_ints", consume).input("a").input("b");

  NodeObjectPtr fun = make_node("consume_ints");
  NodeObjectPtr a   = make_node(10);
  NodeObjectPtr b   = make_node(20);

  ASSERT_EQ(fun->n_inputs(), 2u);
  fun->bind_input(0, a);
  fun->bind_input(1, b);

  EXPECT_EQ(fun->get_input(0), a);
  EXPECT_EQ(fun->get_input(1), b);
}

TEST(NodeObject, BindingStateQueries)
{
  NodeObject::register_elementary_type<int>();

  auto add = [](int a, int b) { return a + b; };
  coral::register_function("add", add).input("a").input("b");

  NodeObjectPtr fun = make_node("add");
  ASSERT_EQ(fun->n_inputs(), 2u);
  ASSERT_EQ(fun->n_outputs(), 1u);

  EXPECT_FALSE(fun->is_input_bound(0));
  EXPECT_FALSE(fun->is_input_bound(1));
  EXPECT_TRUE(fun->has_unbound_inputs());

  NodeObjectPtr a   = make_node(1);
  NodeObjectPtr b   = make_node(2);
  auto          out = fun->get_output(0);

  fun->bind_input(0, a);
  fun->bind_input(1, b);
  (*fun)();
  EXPECT_EQ(out->get<int>(), 3);

  EXPECT_TRUE(fun->is_input_bound(0));
  EXPECT_TRUE(fun->is_input_bound(1));
  EXPECT_FALSE(fun->has_unbound_inputs());
  EXPECT_TRUE(fun->get_output(0)->ready());

  NodeObjectPtr value = make_node(3);
  EXPECT_THROW(value->get_output(1), std::runtime_error);
  EXPECT_THROW(value->get_input(0), std::runtime_error);
  EXPECT_THROW(value->is_input_bound(0), std::runtime_error);
  EXPECT_THROW(value->is_passthrough_input(0), std::runtime_error);
}

TEST(NodeObject, PassThroughOutputBindingState)
{
  NodeObject::register_elementary_type<int>();

  auto bump = [](int &a) { ++a; };
  coral::register_function("bump", bump).input("a");

  NodeObjectPtr fun = make_node("bump");
  ASSERT_EQ(fun->n_inputs(), 1u);
  ASSERT_EQ(fun->n_outputs(), 1u);

  EXPECT_TRUE(fun->is_passthrough_input(0));

  NodeObjectPtr value = make_node(1);
  fun->bind_input(0, value);

  EXPECT_EQ(fun->get_output(0), value);
  EXPECT_THROW(fun->is_passthrough_input(1), std::runtime_error);
}
