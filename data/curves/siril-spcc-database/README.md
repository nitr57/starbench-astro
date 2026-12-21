# Siril SPCC database (basic subset and optional download)

Starbench ships seven curve files from the
[Siril SPCC database](https://gitlab.com/free-astro/siril-spcc-database). These contain the
IMX477 channels, three generic filters and illuminants D50, D65 and E. The full database is
optional. Only after consent does Starbench fetch an archive directly from the project.
The following credits cover both the basic subset and the additional online data.

- **Origin:** the repository above, commit `304efb29396e0aaf7a38adb10ef01fc8b236e70d` of
  2026-10-31, copied on 2026-12-10.
- **Unchanged:** all retained curve files, `spcc-database-schema.json` and `LICENSE.md` match
  upstream byte for byte. `UPSTREAM-README.md` is the upstream `README.md` under another name.
  This file is Starbench's.
- **Optional archive:** Starbench checks the tar stream against a pinned digest and reads
  271 JSON files in memory. It ignores helper scripts, root files (including the invalid
  `SIGHTRON_Comet_BP.json`) and the case duplicate `wb_refs/Star_M9iii.json`.
  The user copy contains the upstream documentation and licence.
- **Licence:** the collection is licensed under the GNU General Public License, version 3
  (`GPL-3.0-only`), whose text is `LICENSE.md`. Starbench is licensed under version 3 or any later
  version (`GPL-3.0-or-later`). Both allow GPL version 3 for their respective contributions.
  The collection licence does not settle the terms for individual source datasets.
- **External profiles.** See `docs/data-licences.md` in the source tree.
  The 18 Canon and Nikon camera profiles include measurements from the
  [RIT Camera Spectral Sensitivity Database](https://www.gujinwei.org/research/camspec/db.html).
  Copyright (C) Rochester Institute of Technology. All rights reserved.
  [CC BY-NC-SA 4.0](https://creativecommons.org/licenses/by-nc-sa/4.0/) applies to the RIT
  data. See `licenses/CC-BY-NC-SA-4.0.txt` in packages.
  Jun Jiang, Dengyu Liu, Jinwei Gu and Sabine Süsstrunk, “What is the Space of Spectral
  Sensitivity Functions for Digital Color Cameras?”, WACV 2013. Siril presents the channels
  in JSON with wavelength and response values, in some cases with trimmed endpoints.
  For `osc_sensors/Canon_EOS600D.json` all three channels end at 710 nm. The green sample at 710 nm and the blue samples at
  700 and 710 nm differ from RIT and extend the corresponding SVO profiles.
  Rights to the complete modified file are under review.
- **Other source credits:**
  - The [SVO Filter Profile Service](https://svo2.cab.inta-csic.es/theory/fps/) “Carlos
    Rodrigo” is supported by MCIN/AEI/10.13039/501100011033, grant PID2023-146210NB-I00.
    Rodrigo et al. (2024), A&A 689, A93, Rodrigo et al. (2012) and Rodrigo and Solano (2020).
    The SVO Nikon blocking filters reference
    [Kolari Vision](https://kolarivision.com/articles/internal-cut-filter-transmission/).
  - Stellar library by A. J. Pickles (1998), PASP 110, 863, via
    [ESO](https://www.eso.org/sci/facilities/paranal/decommissioned/isaac/tools/lib.html).
  - [SWIRE templates](https://www.iasf-milano.inaf.it/~polletta/templates/swire_templates.html),
    M. Polletta et al. (2007), ApJ 663, 81.
  - Johnson-Cousins responses from [M. S. Bessell](https://doi.org/10.1086/132749)
    (1990), PASP 102, 1181, Table 2.
- **Sony IMX477:** `osc_sensors/Sony_IMX477.json` contains three digitised channels from
  [the HQ camera graph](https://www.raspberrypi.com/documentation/accessories/images/hq.png)
  in the [online manual](https://www.raspberrypi.com/documentation/accessories/camera.html)
  for the High Quality Camera without its IR-cut filter. © 2012–2026 Raspberry Pi Ltd.
  The [documentation licence](https://www.raspberrypi.com/licensing/) for the graph is
  [CC BY-SA 4.0](https://creativecommons.org/licenses/by-sa/4.0/). The Siril contributors
  converted the plot to wavelength and relative response pairs. Starbench retains their
  JSON unchanged. See `licenses/CC-BY-SA-4.0.txt` for the terms and warranty disclaimer.
- **CIE data:** The following distributions retain their own licence,
  [CC BY-SA 4.0](https://creativecommons.org/licenses/by-sa/4.0/). The International Commission
  on Illumination (CIE), Vienna, Austria, published both tables. The JSON files represent the
  CSV wavelengths in angstroms instead of nanometres (multiply by ten). All 531 spectral
  values per table are unchanged.
  - `wb_refs/Std_illum_D50.json`, CIE 2022,
    [CIE standard illuminant D50](https://doi.org/10.25039/CIE.DS.etgmuqt5).
  - `wb_refs/Std_illum_D65.json`, CIE 2019,
    [CIE standard illuminant D65](https://doi.org/10.25039/CIE.DS.hjfjmt59).
- **Attribution:** the files name the makers and sources of their data (`manufacturer`,
  `dataSource`); the database is maintained by the Siril project and its contributors.

The quality marker of each curve (`dataQualityMarker`) is defined in `UPSTREAM-README.md`;
Starbench shows it in words.

When updating, review the permitted subset and the optional archive separately. Update the
inventory and verify the revision, SHA-256, file count, identifiers and samples before release.
