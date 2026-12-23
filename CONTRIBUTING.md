# Contributing

Thank you for considering a contribution to Starbench. The project is at an early stage, so the most
useful contributions right now are discussion of the plans in [docs/](docs/), bug reports once there
is something to run, and focused code changes that fit the current state of the project.

Before starting a substantial change or a new feature, open an issue and agree on scope first. That
avoids duplicate work and changes that do not fit the plan.

## Ways to contribute

- Reporting bugs and suggesting improvements
- Fixing bugs and implementing agreed features
- Writing or improving documentation
- Testing on hardware and platforms the maintainers do not have
- Providing freely licensed test images

## Reporting bugs

1. Check that the problem still exists on the latest version of the `develop` branch.
2. Check the issue tracker for an existing report. If one describes exactly your problem, add your
   information there. "Me too" without details does not help.
3. Otherwise open a new issue with:
   - what you did, step by step,
   - what you expected and what happened instead,
   - your operating system, graphics card and driver version: Help › About Starbench › Copy puts
     them on the clipboard with the version and the build; without the window,
     `starbench-cli --version` and `starbench-cli devices` print the version and the devices,
   - only the log lines needed to understand the problem.

Before posting, remove names, local paths, private coordinates, access keys and other personal
information from the report and attachments. Copy omits the local file and folder fields.
Use [Privacy and support](docs/privacy.md) to check log excerpts, screenshots and sample files.
If you see sensitive information in a report, ask the author to remove it without quoting it
or copying it into another issue. Request a synthetic example where possible. Follow the
[moderation and removal procedure](docs/privacy.md#moderation-and-removal) for requests
concerning an existing report or attachment.

## Contributing code

1. Fork the repository and create a branch from `develop`.
2. Make your change. Keep it to one feature or fix.
3. Add or update tests for behaviour you change. If something cannot reasonably be tested
   automatically, describe how you verified it by hand.
4. Run the relevant checks locally and make sure no unintended files are included.
5. Open a pull request against `develop` and fill in the pull request template.
6. Expect discussion and requests for changes during review.
7. On your first contribution, add your preferred public name or pseudonym to
   [AUTHORS](AUTHORS) if you would like a credit. You may also leave your name out.
   Keep email addresses and other private details out of the file.

### Coding rules

- The engine is C++ and must not depend on Qt. The user interface is Qt 6 Widgets.
- Every process needs a CPU implementation. A GPU implementation is optional and must agree with the
  CPU result within the tolerance stated for that process.
- Do not introduce new build warnings. If one must stay, say why in the pull request.
- Format C++ code with the `.clang-format` file in the repository.
- The Python interface (`python/`) binds the engine's general interface: images, files,
  statistics, processes by their declarations and GPU devices. It contains no code for a
  particular process. Its tests are in `python/tests` and run with pytest through ctest.
- Start new Starbench source, CMake, workflow and Python files with
  `SPDX-License-Identifier: GPL-3.0-or-later` in a comment. Preserve the applicable
  licence and notices for third-party material, including generated data tables.

### Adding a process

1. Write `engine/src/processes/<identifier>.cpp`. It defines a class derived from
   `starbench::Process` with the complete declaration (identifier, label, summary, description,
   parameters with ranges, steps and help texts written for the user), the check of parameter
   combinations if one is needed, and `compute`, which builds the result from the unchanged input
   with `detail::parallel_for` (from `process/parallel.h`). A process that writes every sample of
   its result creates it with `Image::uninitialized`. It ends with the function
   `std::unique_ptr<Process> make_<identifier>()` in namespace `starbench::processes`.
2. Cite the published description of the algorithm in a comment next to the implementation (see
   [docs/provenance.md](docs/provenance.md)).
3. Add one line `X(<identifier>)` to the list in `engine/src/processes/registry.cpp`, in
   alphabetical order.
4. Add the source file to the `target_sources` list of processes in `engine/CMakeLists.txt`.
5. Write `tests/<identifier>_test.cpp` with the behaviour of the process (known values, edge cases,
   NaN, mono and RGB, the parameter check) and add it to the list of process tests in
   `tests/CMakeLists.txt`. The generic checks in `tests/process_test.cpp` run on the new process
   without changes.
6. Run `starbench-cli describe <identifier>` and read the text as a user would.

A process may also get a GPU implementation once its CPU implementation is the reference (see
[GPU](docs/developer/gpu.md#a-process-on-a-device) and
[GPU exactness](docs/methods/gpu-exactness.md)):

1. Write the tile kernel `engine/src/processes/<kernel>.comp` following the tile kernel convention
   in `engine/src/gpu/tiled_kernel.h`. It starts with the licence line and a comment that explains
   the computation, cites the published description and derives the largest difference from the
   CPU result. Decide special values (NaN, infinities) by the bits of the samples, with `uint`
   arrays, never by floating-point comparisons, and mark expressions whose order matters
   `precise`. A kernel that repeats the CPU's double operations in the same order with the
   `f64_*` functions of the prelude (`engine/src/gpu/float64_way.h`) gives the CPU's result bit
   for bit (tolerance 0), as `curves.comp` and `gaussian_smoothing.comp` do; such a kernel
   declares whether it divides in `float64_declarations` (`engine/src/gpu/tiled_kernel.cpp`).
2. Add the file to the `starbench_embed_kernels` call in `engine/CMakeLists.txt`. Its text is then
   available as `kernels::<kernel>` from `"kernels/<kernel>.comp.h"`.
3. Set `declaration.gpu` to a `GpuImplementation` with the tolerance from the analysis.
4. Override `compute_on_gpu`: compute the kernel's parameters on the host and call
   `detail::run_tile_kernel` with the kernel, its margin and the parameter blocks. Work that stays
   on the CPU, such as statistics, uses a part of the context, so that progress still runs from 0
   to 1 once.
5. The generic tests in `tests/process_test.cpp` check the tolerance on difficult images, the
   independence of the tile size, progress, cancellation and failures on every device without
   changes. Add a test that tries to break the tolerance with extreme parameters and samples, as
   `tests/midtone_transfer_gpu_test.cpp` does, and run the tests with
   `STARBENCH_REQUIRE_GPU=1 STARBENCH_REQUIRE_VALIDATION=1` on a graphics card and on lavapipe.

The command line, the Python interface and the process windows of the graphical program pick the
process up from the list. A new process needs no Python code: its Python function, signature and
docstring are generated from the declaration, and the Python tests compare every process with the
command line. It does need a symbol, a group, the texts for translation, its credits, an entry in the
tests that list every process and a page. [Adding a process](docs/developer/process-declarations.md#adding-a-process)
names these places and the parameter identifiers that are taken already, such as `image`, `device`,
`threads`, `progress`, `max_tile_pixels` and `gpu_accuracy`.

## Licence of contributions

By submitting your original work for inclusion in Starbench, you agree to distribute it under
`GPL-3.0-or-later`. This includes code, tests, documentation, translations and artwork. You
retain your rights. There is no separate contributor licence agreement or sign-off requirement.

Check that you have permission to contribute the work, including any parts created with others
or for an employer or client. Credit each contributor as they request. A public name in
[AUTHORS](AUTHORS) is optional. Required copyright and licence notices remain in place.

For third-party material, identify the affected files, original work, author or rights holder,
source and revision, licence and changes. Include any required notices and credit the original
work alongside an adaptation. For generated assets, record the inputs and generator as well.
Follow [Provenance](docs/provenance.md) and the [Distribution review of bundled data](docs/data-licences.md).
If permission is uncertain, discuss the source before submitting the material.

## AI and tool-assisted contributions

AI tools and other content-generating tools may be used to assist with contributions, but the human
contributor remains fully responsible for everything submitted.

Trivial tool use does not require disclosure. This includes formatting, spelling or grammar cleanup,
identifier completion, simple boilerplate completion and purely mechanical renames.

If a meaningful amount of code, tests or documentation was generated or materially shaped by an AI
tool or another non-trivial generation tool, name the tool or model in the pull request description.

Do not submit generated content that you do not fully understand or cannot defend during review.

The submitting human is responsible for correctness, provenance, licensing compliance and compliance
with the rules of this repository.

Maintainers may ask for additional explanation or validation of AI-assisted submissions, and may
reject submissions that lack sufficient transparency, understanding or verification.

## Branches

- `develop` is the development branch. Target it when opening a pull request.
- `main` is the default branch and holds the code for releases.

A release is made from a version tag `v<version>` by the workflow `release.yml`, which creates a
draft release for the maintainer to check and publish; see "Releases" in
[docs/licensing.md](docs/licensing.md#releases).
