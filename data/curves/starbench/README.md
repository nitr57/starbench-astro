# Starbench curve collection

## Shared monochrome quantum efficiency

`Sony_IMX455_mono.json` contains a single absolute quantum efficiency (QE) measurement
of a QHY600M Pro with the Sony IMX455 monochrome sensor. The IMX411, IMX461, IMX533 and
IMX571 mono profiles use it as an approximation. Their camera windows, coatings and
responses can differ. The profile does not include a separate window correction.
For precise work, import a response measured for your own camera.

**Source and licence**

Miguel R. Alarcon, Javier Licandro, Miquel Serra-Ricart, Enrique Joven, Vicens Gaitan
and Rebeca de Sousa (2023), *Scientific CMOS sensors in Astronomy: IMX455 and IMX411*,
[arXiv:2302.03700v2](https://arxiv.org/abs/2302.03700v2),
[Figure 10, p. 11, section 3.4](https://arxiv.org/pdf/2302.03700v2#page=11).
The preprint and this derived profile are licensed under
[Creative Commons Attribution 4.0 International](https://creativecommons.org/licenses/by/4.0/).
The licence text is included in `licenses/CC-BY-4.0.txt` in distribution packages.

On 2026-12-22 we digitised the centres of the open circles for the QHY600M Pro
in the vector plot. We converted percentages to fractions of electrons per incident
photon, rounded to four decimal places and stored all 31 points at 25 nm intervals
from 350 to 1100 nm. We kept the plotted values without smoothing, extrapolation or
normalisation. The four decimal places describe the digitisation. The authors estimate
a systematic uncertainty of about 2% in the measurement.
The filled symbols for the QHY411M in the same figure were excluded.

The file uses the Siril SPCC format with a Starbench extension, `proxyFor`. Each
listed mono model keeps its own name and existing identifier for camera matching
and saved settings. All five profiles use the same samples. The quality marker 2
indicates digitisation from a published plot.

## Cameras and their sensors

`cameras.tsv` is licensed under GPL-3.0-or-later. It maps camera names to sensors for
colour calibration suggestions based on the image header (INSTRUME).
It is a text file with five tab-separated columns. Each row gives the maker, the
camera as its maker names it, the sensor as the collections name it, `colour` or `mono`, and the
maker's page that states the sensor. Each line was taken on 2026-12-11 from that page; only the
names and the kind were noted. Only cameras whose sensor has a curve in the collections are
listed, and a camera whose page did not state its sensor and kind plainly was left out. Lines
starting with `#` are comments, and the first line names the columns.

A user adds cameras in a file of the same form named `cameras.tsv` in the folder of imported
curves (`starbench-cli curves` names it); its lines are read before these, and a broken line is
reported without hiding the others. A camera that both files name with different sensors is
shown as ambiguous rather than suggested.
