<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Distribution review of bundled data

The inventory in `packaging/data-licences.json` covers the files under `data/`, the interface
fonts, compiled letter outlines, reference spectra and temperature calculation. It records
the basis for each group and the digest of the reviewed files. It excludes user imports and
remote catalogues. See [licensing](licensing.md) for the services and [provenance](provenance.md)
for the measurement and conversion methods.

## Scope of the review

Starbench Astro publishes its source and free binary packages as a non-commercial project.
That purpose matters for [non-commercial terms](https://creativecommons.org/faq/).
Free access, an invitation to cite a work or permission to use a tool for research alone
does not establish the right to redistribute its contents. Check the planned use, each
data source and the terms on adaptations independently of the licence of the software.

## Basic subset and optional Siril SPCC download

[Upstream](https://gitlab.com/free-astro/siril-spcc-database) supplies the collection under
GPL-3.0-only. See its [local record](../data/curves/siril-spcc-database/README.md) for the
revision, credits and exceptions. Only `cie`, `model` and `raspberry-pi` are bundled
(seven files, nine curves). The schema and documentation have their own inventory group.
Starbench adds five mono profiles from a single measurement. The full archive is downloaded
directly by the user after consent. It supplies all 271 files below, including the seven
already present. The other 264 profiles add 398 curves. There is no Starbench mirror.
The following review covers the upstream collection as well as the bundled subset.

| Group | Files | Curves | Basis for distribution or missing evidence |
| --- | ---: | ---: | --- |
| cie | 2 | 2 | CC BY-SA 4.0, separate from the collection |
| model | 4 | 4 | Three mathematical profiles and equal-energy E, GPL-3.0-only as supplied |
| pickles | 131 | 131 | ESO copies of Pickles (1998), original grant unresolved |
| swire | 13 | 13 | Galaxy templates including three starburst spectra, citation only |
| rit | 17 | 51 | RIT, CC BY-NC-SA 4.0, non-commercial distribution only under this grant |
| svo | 11 | 13 | Ten Kolari blocking filters and three EOS 600D channels, unresolved |
| bessell | 1 | 5 | Johnson filters, Bessell (1990) Table 2, original grant unresolved |
| tables | 9 | 25 | Manufacturer tables and spectrometer data, original grants unresolved |
| raspberry-pi | 1 | 3 | IMX477 graph in the online documentation, CC BY-SA 4.0 |
| profiles | 82 | 160 | Plots, sensors and other sources, individual permissions unresolved |

- The [D50](https://files.cie.co.at/Publications-datasets/CIE_std_illum_D50.csv_metadata.json)
  and [D65](https://files.cie.co.at/Publications-datasets/CIE_std_illum_D65.csv_metadata_v2.json)
  metadata specify CC BY-SA 4.0. All 531 wavelength and power pairs in each table match after
  conversion of nm to angstroms. The collection README gives the citations and changes.
- [ESO](https://www.eso.org/sci/facilities/paranal/decommissioned/isaac/tools/lib.html)
  describes copies for reference and identifies updated spectra. The
  [archive policy](https://www.eso.org/cms/eso-data-access-policy.html) alone does not establish
  that the third-party library on this page is covered.
  [MAST](https://archive.stsci.edu/hlsp/reference-atlases)
  also lists a Pickles atlas under CC BY 4.0. Do not transfer that licence to the ESO files.
  A replacement from MAST needs verified files, units, sampling, transformations and attribution.
- [SWIRE](https://www.iasf-milano.inaf.it/~polletta/templates/swire_templates.html) requests
  a reference to Polletta et al. (2007), ApJ 663, 81. The
  [SVO Filter Profile Service](https://svo2.cab.inta-csic.es/theory/fps/) requests acknowledgement.
  Neither request establishes redistribution terms for all the underlying contributions.
- [Bessell (1990)](https://doi.org/10.1086/132749), manufacturer tables, graph readings and
  community contributions need separate evidence. `manufacturer` and `dataSource` in the
  individual files identify their sources to varying degrees. Several specify only the method.
  A publicly accessible graph or download gives no conclusive answer about reuse of the table.

## Findings by source

The pinned [Siril archive](https://gitlab.com/free-astro/siril-spcc-database)
at revision `304efb29396e0aaf7a38adb10ef01fc8b236e70d` matches all 271 original profile files.
The technical integrity check does not establish redistribution rights. Keep older builds,
their downloadable artifacts and repository history in mind before publication.

### SVO and RIT camera data

The `ProfileReference` fields in the [SVO service](https://svo2.cab.inta-csic.es/theory/fps/)
identify two sources. The camera channels refer to the
[RIT database](https://www.gujinwei.org/research/camspec/db.html). RIT offers its measurements
under [CC BY-NC-SA 4.0](https://creativecommons.org/licenses/by-nc-sa/4.0/legalcode.en).

- In 17 camera profiles all 1,527 wavelength and response pairs match RIT on the retained
  ranges. These profiles are only in the optional download. The notices retain source,
  author, copyright and licence information. The non-commercial condition applies to
  the measurements independently of the software licence.
- The Canon EOS 600D remains in Siril. Of its 96 samples, 93 agree exactly with both SVO and
  RIT. Green at 710 nm and blue at 700 and 710 nm are beyond the SVO endpoints and differ from
  RIT. The RIT terms alone do not establish the rights to the complete modified profile.
- All ten Nikon blocking filters agree exactly with SVO. Their source is
  [Kolari Vision](https://kolarivision.com/articles/internal-cut-filter-transmission/).
  Obtain separate evidence for these measurements.

### Spectral replacements

The [MAST grid](https://archive.stsci.edu/hlsps/reference-atlases/cdbs/grid/) is a candidate
for an independent import with the attribution, DOI and change information required for
[REFERENCE-ATLASES](https://archive.stsci.edu/hlsp/reference-atlases).

- Pickles. Matched all 131 `pickles/dat_uvk/pickles_uk_*.fits` files by original filename.
  On the 343 Gaia XP wavelengths, after fitting one scale factor per spectrum, the relative
  Euclidean residual ranges from 0.081% to 1.051% (median 0.430%). With a flat photon detector
  and the three ideal 100 nm bands from 400 to 700 nm, the largest relative change in B/G or
  R/G is 0.3264% for `spcc.star_m10iii`. This comparison does not bound errors for other
  filters. Keep the existing IDs tied to their original data. Offer different spectra under
  distinct IDs unless equivalence has been demonstrated.
- SWIRE. The three ellipticals and six spirals agree exactly with MAST on 660 of 762 samples
  per spectrum. The remaining 102 UV samples precede the first MAST sample. The average spiral
  matches the mean of S0, Sa, Sb, Sc, Sd and Sdm on the shared grid within 1e-12 relative error.
  The MAST SWIRE directory has no corresponding Arp 220, NGC 6090 or M82 files. Cutting the UV
  tail changes the supported range, even if ordinary visible filters are unaffected.
- Bessell. All five piecewise linear responses agree with the
  [Speclite definitions](https://speclite.readthedocs.io/en/stable/filters.html) on the union of
  their knots after unit conversion and extension by zero. Both cite the same Table 2. Verify
  the rights to that table before importing another copy. The [publisher's record][pasp]
  reserves rights and gives no specific permission for non-commercial software redistribution.

[pasp]: https://iopscience.iop.org/article/10.1086/132749

### Instruments and tables

- For the 25 tabulated curves, review Astrodon (5), Astronomik (9), Chroma including SDSS (8),
  the two SearchLight records and the contributor's LEVIATHAN measurement separately. Obtain
  confirmation of rights to the actual numeric files, including smoothing and resampling.
  [SearchLight](https://searchlight.idex-hs.com/Help) describes research use and exporting
  spectra for analysis. This does not resolve public redistribution of the two filter tables.
- The [Raspberry Pi manual](https://www.raspberrypi.com/documentation/accessories/camera.html)
  links the precise `hq.png` graph named by all three IMX477 channels. The
  [online documentation grant](https://www.raspberrypi.com/licensing/) is CC BY-SA 4.0,
  subject to an exception for material from the eLinux wiki. No such origin was indicated for
  this HQ camera graph. The inventory records the graph licence, with the conversion credited
  to Siril. See [CC compatibility][cc] for the one-way compatibility of BY-SA 4.0 with
  GPLv3 for adaptations.
- The other 82 files comprise 150 curves marked as readings from plots and ten marked as
  tabulated or academic. The latter are the mono and colour IMX178, Nikon D750 and Samsung
  ISOCELL. Record the original dataset, contributor and terms for each. Start with the camera
  mappings in `cameras.tsv` and keep the generic mono profile in scope. For new measurements
  document the instrument, sample, method, uncertainties and grant. Do not silently substitute
  a similar sensor or a newly measured filter for an existing profile.

[cc]: https://creativecommons.org/share-your-work/licensing-considerations/compatible-licenses/

## Other bundled material

- The five Starbench mono profiles share a digitisation of the QHY600M Pro (IMX455)
  measurement in [Alarcon et al., Fig. 10](https://arxiv.org/abs/2302.03700v2) under
  [CC BY 4.0](https://creativecommons.org/licenses/by/4.0/). See the
  [attribution and changes](../data/curves/starbench/README.md). The camera list
  records product facts separately under GPL-3.0-or-later.
- The five measured reference spectra from MAST are covered by CC BY 4.0. The package carries
  the [credits, DOI and transformations](../packaging/licenses/reference-spectra.txt).
- The `temperature-formula` group covers Starbench code and synthetic tests. The default
  is an implementation of [Montalto et al., equation 4][temperature] with end corrections.
  The earlier 60-row extract has been removed. The optional local table is neither fetched
  nor bundled. Its attribution in the notices is for people using their own copy. A citation
  request alone does not grant permission to redistribute that file. Keep user tables out of
  source archives and packages. Review older revisions and artifacts separately before
  publication, since this inventory only checks the current tree.
- Inter 4.1 and the Inter and Noto Serif outlines are under OFL-1.1. The files and generator
  identify the versions and authors. Both licence notices accompany the programs.

## Review procedure

Run `python3 packaging/compliance.py` from the checkout to list the outstanding evidence.
Use `python3 packaging/compliance.py --public` for the project's own publication check.
Public CI and tagged builds use this mode. It rejects unresolved rights in bundled files.
The guard for optional SPCC files applies even to private builds.
`NOASSERTION` records a gap in the evidence. It does not assert an infringement. The source job
blocks public CI downloads and all tagged releases while any such group remains. Private CI
reports the gaps. A group with a `blocker` stays blocked even if its collection licence changes.
Remove that field only after documenting the resolution for all affected files.
A private repository must pass this check before changing visibility.
Consider existing downloadable artifacts separately before opening the repository.

For new or changed files, record the source and licence after reviewing the original terms.
Split groups with different rights. Update the attribution and package notices. The checker
prints a new digest on mismatch. It hashes sorted UTF-8 repository paths, each followed by a
zero byte and the binary SHA-256 of the file (CRLF normalised to LF except for fonts).
A changed digest requires review. If terms remain unresolved, obtain permission, replace the
material with a documented source or exclude it from both the published source and packages.
Check the actual packages before publishing the draft. The Windows ZIP must contain the
[installation guide](../packaging/README-WINDOWS.txt) and must leave the Microsoft runtime
and its installers out. A local file check cannot attest to a contract or future URL availability.

[temperature]: https://www.aanda.org/articles/aa/pdf/2021/09/aa40717-21.pdf#page=11
