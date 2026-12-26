#ifndef REGISTER_TYPES_H
#define REGISTER_TYPES_H

#include <deal.II/dofs/dof_handler.h>

#include <deal.II/fe/fe.h>
#include <deal.II/fe/fe_q.h>

#include <deal.II/grid/grid_generator.h>
#include <deal.II/grid/grid_in.h>
#include <deal.II/grid/grid_out.h>
#include <deal.II/grid/tria.h>

#include <nlohmann/json.hpp>

#include <iostream>
#include <sstream>

#include "coral.h"
#include "coral_network.h"
#include "laplace.h"
#include "poisson.h"
#include "utilities.h"

/** \cond INTERNAL */
namespace nlohmann
{
  template <int dim>
  struct adl_serializer<dealii::Point<dim>>
  {
    static void
    to_json(json &j, const dealii::Point<dim> &p)
    {
      j = json::array();
      for (unsigned int i = 0; i < dim; ++i)
        j.push_back(p[i]);
    }



    static void
    from_json(const json &j, dealii::Point<dim> &p)
    {
      for (unsigned int i = 0; i < dim; ++i)
        p[i] = j.at(i).get<double>();
    }
  };
} // namespace nlohmann

/** \endcond */

namespace coral
{
  using namespace dealii;

  inline void
  register_non_dimensional_types()
  {
    // Canonicalize some common standard-library types across compilers.
    coral::detail::set_type_alias<std::string>("std::string");
    coral::detail::set_type_alias<std::ostream>("std::ostream");
    coral::detail::set_type_alias<std::ofstream>("std::ofstream");

    NodeObject::register_elementary_type<std::string>();
    NodeObject::register_elementary_type<unsigned int>();
    NodeObject::register_elementary_type<int>();
    NodeObject::register_elementary_type<double>();
    NodeObject::register_elementary_type<bool>();

    NodeObject::register_elementary_type<types::boundary_id>();
    NodeObject::register_elementary_type<types::subdomain_id>();
    NodeObject::register_elementary_type<types::manifold_id>();
    NodeObject::register_elementary_type<types::material_id>();

    NodeObject::register_elementary_type<std::set<types::boundary_id>>();

    coral::register_constructor<GridOut>();

    coral::register_constructor<std::ofstream, std::string>().input(
      "file_name");
    NodeObject::register_base<std::ofstream, std::ostream>();
    Network::register_node();
  }



  template <int dim, int spacedim>
  inline void
  register_dimensional_types()
  {
    // When dim == spacedim, create aliases to handle both forms:
    // - Static linking produces: Type<2>
    // - Shared library produces: Type<2, 2>
    // This ensures JSON compatibility between plugin and test builds
    if constexpr (dim == spacedim)
      {
        const std::string dims_short = std::to_string(dim);
        const std::string dims_full =
          dims_short + ", " + std::to_string(spacedim);

        // Alias for all dimensional types
        coral::detail::set_type_alias<Triangulation<dim, spacedim>>(
          "dealii::Triangulation<" + dims_full + ">");
        coral::detail::set_type_alias<FiniteElement<dim, spacedim>>(
          "dealii::FiniteElement<" + dims_full + ">");
        coral::detail::set_type_alias<FE_Q<dim, spacedim>>("dealii::FE_Q<" +
                                                           dims_full + ">");
        coral::detail::set_type_alias<DoFHandler<dim, spacedim>>(
          "dealii::DoFHandler<" + dims_full + ">");
        coral::detail::set_type_alias<PoissonSolver<dim, spacedim>>(
          "PoissonSolver<" + dims_full + ">");
      }

    coral::register_constructor<Triangulation<dim, spacedim>>();
    coral::register_constructor<DoFHandler<dim, spacedim>,
                                Triangulation<dim, spacedim>>()
      .input("triangulation");

    const auto dimensions = Utilities::dim_string(dim, spacedim);
    coral::register_function(
      "GridGenerator::generate_from_name_and_arguments<" + dimensions + ">",
      &GridGenerator::generate_from_name_and_arguments<dim, spacedim>)
      .input("triangulation")
      .input("grid_generator_function_name")
      .input("grid_generator_function_arguments");

    coral::register_function("dealii::read_grid<" + dimensions + ">",
                             &read_grid<dim, spacedim>)
      .input("file_name")
      .input("triangulation");

    coral::register_method("Triangulation<" + dimensions + ">::refine_global",
                           &Triangulation<dim, spacedim>::refine_global)
      .receiver("triangulation")
      .input("n_refinements");

    coral::register_method("GridOut::write_vtk<" + dimensions + ">",
                           &GridOut::write_vtk<dim, spacedim>)
      .receiver("grid_out")
      .input("triangulation")
      .input("output_file");

    coral::register_constructor<FE_Q<dim, spacedim>, unsigned int>().input(
      "fe_degree");
    NodeObject::register_base<FE_Q<dim, spacedim>,
                              FiniteElement<dim, spacedim>>();

    coral::register_constructor<PoissonSolver<dim, spacedim>,
                                const Triangulation<dim, spacedim> &,
                                const FiniteElement<dim, spacedim> &,
                                const std::string &,
                                const std::string &,
                                const std::set<types::boundary_id> &,
                                const std::string &,
                                const std::set<types::boundary_id> &,
                                const std::string &>()
      .input("triangulation")
      .input("fe")
      .input("output_file_name")
      .input("rhs_function_expression")
      .input("dirichlet_boundary_ids")
      .input("dirichlet_function_expression")
      .input("neumann_boundary_ids")
      .input("neumann_function_expression");

    coral::register_method("PoissonSolver::solve<" + dimensions + ">",
                           &PoissonSolver<dim, spacedim>::solve)
      .receiver("poisson_solver");

    coral::register_constructor<LaplaceProblem<dim>>();
    coral::register_method("LaplaceProblem::make_grid_from_generator<" +
                             dimensions + ">",
                           &LaplaceProblem<dim>::make_grid_from_generator)
      .receiver("laplace_problem")
      .input("generator_name")
      .input("generator_arguments")
      .input("n_refinements");
    coral::register_method("LaplaceProblem::make_grid_from_file<" + dimensions +
                             ">",
                           &LaplaceProblem<dim>::make_grid_from_file)
      .receiver("laplace_problem")
      .input("file_name")
      .input("n_refinements");
    coral::register_method("LaplaceProblem::run<" + dimensions + ">",
                           &LaplaceProblem<dim>::run)
      .receiver("laplace_problem")
      .input("n_cycles")
      .input("rhs")
      .input("preconditioner_name")
      .input("output_dir");
  }



  inline void
  register_all_types()
  {
    register_non_dimensional_types();
    register_dimensional_types<1, 1>();
    register_dimensional_types<1, 2>();
    register_dimensional_types<1, 3>();
    register_dimensional_types<2, 2>();
    register_dimensional_types<2, 3>();
    register_dimensional_types<3, 3>();
  };

} // namespace coral
#endif
