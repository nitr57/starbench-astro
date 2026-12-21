# Starbench curve collection

Quantum-efficiency curves of monochrome sensors that the Siril SPCC database
(`../siril-spcc-database`) does not have as curves of their own, in the same JSON format, so
that one reader serves both. They are licensed under the licence of this repository,
`GPL-3.0-or-later`. JSON has no comments, so this file carries the notice for the folder.

| File | Sensor | Source of the graph |
|---|---|---|
| `Sony_IMX174_mono.json` | Sony IMX174, mono | ZWO ASI174MM, <https://www.zwoastro.com/product/asi174mm-mono/> |
| `Sony_IMX411_mono.json` | Sony IMX411, mono | QHYCCD QHY411, <https://www.qhyccd.com/scientific-camera-qhy411-qhy461/> |
| `Sony_IMX455_mono.json` | Sony IMX455, mono | ZWO ASI6200MM Pro, <https://www.zwoastro.com/product/asi6200/> |
| `Sony_IMX461_mono.json` | Sony IMX461, mono | ZWO ASI461MM Pro, <https://www.zwoastro.com/product/asi461mm-pro/> |
| `Sony_IMX462_mono.json` | Sony IMX462, mono | ZWO ASI462MM, <https://www.zwoastro.com/product/asi462mm/> |
| `Sony_IMX533_mono.json` | Sony IMX533, mono | ZWO ASI533MM Pro, <https://www.zwoastro.com/product/asi533-pro-series/> |
| `Sony_IMX571_mono.json` | Sony IMX571, mono | ZWO ASI2600MM Pro, <https://www.zwoastro.com/product/asi2600/> |

**Method.** Each curve was read on 2026-12-10 from the quantum-efficiency graph that a camera's
maker publishes on the product page of the camera with the monochrome version of the sensor
(the page is the file's `dataSource`; its `comment` names the graph image, the range and what
the maker states). The graph's axes were calibrated from the positions of labelled ticks or
gridlines, the curve followed by its colour, and the value read every 5 nm over the plotted range
(nothing is extrapolated). Each curve was checked for smoothness and against the peak efficiency
the maker states, and drawn over the original graph to see that the points lie on it. Only the
numbers read from the graphs are kept here, not the images. The quality marker is 2, "scanned
from a plot", as the format defines it.

**Notes.** The graphs of the IMX455, IMX571 and IMX533 are one curve to within 0.0002: the maker
shows the same curve for these sensors of 3.76 µm pixels. The level of the IMX411 curve is the
camera maker's own test of another sensor of that pixel size, as its page says, because the
sensor's maker published only a relative curve. Graphs of "relative response" (such as those
published for the IMX432, IMX428, IMX662 and IMX678 in their mono versions) are not used: where a
page shows both kinds, the relative curve follows the efficiency times the wavelength, a
response per unit of energy rather than per photon, which would not be a quantum efficiency.

## Cameras and their sensors

`cameras.tsv` lists astronomy cameras with the sensor each has and whether it is a colour or a
mono camera, so that the colour calibration can suggest the sensor of the camera an image's
header names (INSTRUME). It is a text file of five columns separated by tabs: the maker, the
camera as its maker names it, the sensor as the collections name it, `colour` or `mono`, and the
maker's page that states the sensor. Each line was taken on 2026-12-11 from that page; only the
names and the kind were noted. Only cameras whose sensor has a curve in the collections are
listed, and a camera whose page did not state its sensor and kind plainly was left out. Lines
starting with `#` are comments, and the first line names the columns.

A user adds cameras in a file of the same form named `cameras.tsv` in the folder of imported
curves (`starbench-cli curves` names it); its lines are read before these, and a broken line is
reported without hiding the others. A camera that both files name with different sensors is
shown as ambiguous rather than suggested.
