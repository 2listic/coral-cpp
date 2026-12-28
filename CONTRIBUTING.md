# Contributing to Coral C++

## Decide where a change belongs

This repository maintains the C++ runtime, SDK, CLI and deal.II plugin.
Use **Coral C++** in prose, `coral-cpp` for the repository and executable,
and `coral::core` for the installed CMake library. The directory
`backends/dealii` and target `coral_backend_dealii` contain a **plugin**.
The [Coral glossary](https://2listic.github.io/coral/manual/reference/glossary/)
defines **backend**, **target**, **delegated workflow** and **registry**.

- For changes to native registration, binding or execution, add coverage
  in `core/tests`. For deal.II operations use `backends/dealii/tests`.
- For changes visible to plugin authors, exercise the installed SDK with
  `tools/contract`. Follow the [build and test instructions](README.md).
- For changes to discovery, saved workflows or public messages, check
  [workflow contract v1](https://github.com/2listic/coral/blob/main/schemas/workflow-contract-v1.md)
  and run the [Coral integration suite](https://github.com/2listic/coral/tree/main/backends/conformance/coral-cpp)
  against the matched CLI and plugins. Keep service and MCP tests in Coral.

## Review a plugin change

1. Compare the old and new native registries. Check each concrete type ID,
   each port ID within its direction, accepted base types and mutable aliases.
2. Open a saved workflow against the updated backend. Check existing edges
   in the delegated registry scope and compare a known result after execution.
   When an ID must change, document the migration in the [plugin guide](doc/ports.md).
3. Update the README and public header comments together. Keep the section
   links used by the [Coral manual](https://2listic.github.io/coral/manual/components/cpp/)
   working. To preview the API pages, run the following from the repository root.

```sh
curl -fsSL https://www.dealii.org/developer/doxygen/deal.tag -o deal.tag
mkdir -p doc/html/doc/examples
cp doc/examples/*.json doc/html/doc/examples/
doxygen doc/Doxyfile
```

Open `doc/html/index.html`. The [documentation job](https://github.com/2listic/coral-cpp/blob/main/.github/workflows/doxygen.yml)
publishes the generated HTML on pushes to main. Leave the downloaded
tag file and generated pages out of commits.

## Development Workflow

### Working on Issues

1. **Create an issue** in the [Coral C++ tracker](https://github.com/2listic/coral-cpp/issues) with title and short description
   - Issue tracker assigns issue number (e.g., #5)

2. **Create planning document** `issues/NNN-issue-name.md`
   - Use the issue number from step 1
   - Fill in Description section (detailed requirements)
   - Fill in Implementation Plan (steps with checkboxes)

3. **Update issue** to link the planning document
   - Add reference to `issues/005-issue-name.md` in issue description

4. **Create feature branch** following naming convention
   ```bash
   git checkout -b 5-issue-name
   # or: N-kebab-case-description
   ```

5. **Implement** following the plan
   - Update Implementation Log in the planning doc as you work
   - Document decisions, challenges, and solutions
   - Commit regularly with clear messages

6. **Open Pull Request**
   - Link to the issue (`Fixes #5`)
   - Reference the planning doc
   - Include summary of changes

---

## Code Style and Documentation Guidelines

### No Emojis
**Emojis are strictly banned everywhere in the project.**

This includes:
- Source code (comments, strings, documentation)
- Commit messages
- Issue descriptions
- Planning documents (`issues/*.md`)
- Pull request descriptions
- README files
- All other documentation

Use clear, professional text instead. For status indicators in markdown:
- Use text: `Status: Completed`, `Status: In Progress`
- Use checkboxes: `- [x]` for completed, `- [ ]` for pending
- Use symbols if needed: `✓` (checkmark) is acceptable, but text is preferred

---

## Planning Document Structure

The [design notes](https://github.com/2listic/coral-cpp/tree/main/issues)
record decisions for individual branches. Each issue has a corresponding
Markdown file in `issues/`.

**Filename:** `NNN-kebab-case-description.md` (e.g., `005-reference-handling.md`)

**Template:**
```markdown
# Issue #NNN: Title

**Status:** In Progress | Completed | Closed
**Branch:** `N-branch-name`
**Issue:** #NNN

---

## Description

[Detailed requirements, context, motivation - written by issue author]

---

## Implementation Plan

[Step-by-step approach with checkable tasks - written collaboratively]

- [ ] Step 1: Description
  - [ ] Subtask 1.1
  - [ ] Subtask 1.2
- [ ] Step 2: Description
- [ ] Step 3: Description

---

## Implementation Log

[Chronological log of decisions and progress - written during development]

### YYYY-MM-DD
- **Decision:** What was decided
  - **Rationale:** Why this choice
- **Implemented:** What was done
- **Challenge:** What problem arose
  - **Solution:** How it was solved

---

## Outcome

[Final summary when completed - what was achieved]
```

## Questions?

If you have questions about contributing, please open an issue for discussion.
