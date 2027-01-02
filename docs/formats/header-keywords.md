<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Header keywords

A header keyword is a name of at most eight characters with a value and a comment, such as
`EXPTIME = 300.0 / [s] exposure time`. FITS files hold them as records [S1], XISF files as elements
`FITSKeyword` [S2]. This page lists the keywords that Starbench reads by name or writes itself. TIFF
files and the pictures made by an [export](export.md) get none.

## Format

### Values

| Type | In a FITS file | In an XISF file |
|---|---|---|
| Text | `'Ha'`, an apostrophe inside doubled | the same in the attribute `value` |
| True or false | `T`, `F` | the same |
| Whole number | `120`, 64 bits with a sign | the same |
| Real number | `1.5`, `2E-3`, `2D-3` | the same |
| Undefined | nothing after the `=` | an empty `value` |
| Commentary (`COMMENT`, `HISTORY`, blank name) | text without a value | the text in the attribute `comment`; where that is empty, the text in `value` |

- Where a keyword is read as a number, a text that holds a number counts too. An occurrence without a
  usable number is passed over, and the next one of the same name is read. This holds for the exposure and
  the camera, the pointing, the solution, the noise, the weights and the star signal. Exceptions:
  - For the airmass, the altitude and the temperature of the focuser, for the noise in Frame Review, and
    for Annotate and the File Browser only the first occurrence counts.
  - For the flux scale and the area all frames cover only the first occurrence counts, and it must be a
    number and not a text.
  - For the sky grid (`SKYGRIDA` and so on) the last occurrence counts.
  - The numbers of frames that Field Illumination reads must be numbers and not texts.
- In the tables, "number" means a whole or a real number. "nn" is the number of the channel with two
  digits, from 00.
- "Stacking" means Integration, Drizzle Integration, Split Stack and Comet Stacking.
- Times are texts in the form `YYYY-MM-DDThh:mm:ss`, with or without a fraction of the second.
- A keyword that Starbench does not know stays in the header with its value and comment. FITS and
  XISF files keep it when they are saved. What a file cannot hold of it stands in
  [Image files](image-files.md#fits).

The window [Image Header](../processes/image_header.md) shows the header of an image, edits it and
says for a keyword which part of Starbench reads it. Its page has the
[rules for names, values and comments](../processes/image_header.md#limits).

### Records of the file

These records describe the file and not the image. They are read to decode the file, and then they are
not part of the header of the image. No edit may name them.

| Keyword | Type | Meaning | In the FITS files Starbench writes |
|---|---|---|---|
| `SIMPLE` | logical | the file follows the standard; `F` is refused | `T`, first record |
| `BITPIX` | whole number | bits and kind of the samples | 8, 16, 32 or -32 |
| `NAXIS`, `NAXIS1`, `NAXIS2`, `NAXIS3` | whole number | number of axes; width, height, channels | `NAXIS3` only with more than one channel |
| `BZERO`, `BSCALE` | number | offset and factor of the stored numbers | for 16 and 32-bit integers: 32768 or 2147483648, and 1 |
| `BLANK` | whole number | the stored integer that stands for "no value" | not written |
| `ROWORDER` | text | `TOP-DOWN` or `BOTTOM-UP`: which row the file starts with [S3] | `TOP-DOWN` |
| `DATE` | text | when the file was written, in UTC | time of the save, to the second |
| `CONTINUE` | text | goes on with a long text | where a text needs it |
| `XTENSION`, `PCOUNT`, `GCOUNT`, `GROUPS` | | kind of an extension; what is not supported is refused | not written |
| `EXTEND`, `CHECKSUM`, `DATASUM` | | not used | not written |
| `END` | | end of the header | last record |

An XISF file gives the time of its writing in the property `XISF:CreationTime` instead of `DATE`.
`starbench-cli info` prints either as `written`. The File Browser shows it as Written, and the window
Image Header in the row `DATE`.

`ZIMAGE` is read only in an extension, where it marks a compressed image, which is refused. Anywhere else it
is an ordinary keyword that stays in the header and can be edited.

### Exposure and camera

| Keyword | Type, unit | Meaning | Written by | Read by |
|---|---|---|---|---|
| `EXPTIME` | number, s | exposure; in a stack the total of all frames | camera raw files, the reader of an XISF file that gives the exposure only [as a property](#exposure-from-xisf-properties), stacking, if every frame gives its exposure (otherwise removed) | Calibration, Make Master, Integration, Drizzle Integration, Preprocessing, File Browser, Annotate, astronomy tools |
| `EXPOSURE` | number, s | exposure, used where `EXPTIME` is missing | | the same without Annotate; removed by stacking |
| `DIT` | number, s | exposure of one frame of a stack [S4] | stacking, if all frames have the same (otherwise removed); XISF reader as above | read before `EXPTIME` as the exposure of one frame |
| `TEXPTIME` | number, s | total exposure of a stack [S4] | stacking, as `EXPTIME`; XISF reader as above | marks `EXPTIME` as a total; without `DIT` the exposure of one frame is then not known |
| `DARKTIME` | number, s | time over which dark current was collected | | [Calibration](../procedures/calibration.md#the-factor-of-the-dark), before the exposure; removed by stacking if the frames differ |
| `CCD-TEMP` | number, °C | temperature of the sensor | | Calibration, Make Master, Integration, Drizzle Integration, Preprocessing |
| `SET-TEMP` | number, °C | set temperature, used where `CCD-TEMP` is missing | | the same |
| `GAIN` | number | gain setting; ISO speed for a camera raw file | camera raw files | the same |
| `OFFSET` | number | offset setting | | the same |
| `ISOSPEED` | number | ISO speed | camera raw files | scripts only |
| `EGAIN` | number | electrons per data number | | Integration and Drizzle Integration, for Sensor Noise Clipping with Gain from the header |
| `XBINNING`, `YBINNING` | number | pixels binned along the row and the column | multiplied by Resample when it bins; copied from the dark to a defect map | the same as `GAIN`; Field Illumination; `XBINNING` is shown with the approximate pointing |
| `READOUTM` | text | readout mode; `14 bit` for a camera raw file | camera raw files | Preprocessing |
| `IMAGETYP` | text | kind of frame | defect maps (`Defect map`) | [Preprocessing](../procedures/preprocess.md#how-frames-are-recognised), Field Illumination; the image type of an XISF file that is written |
| `INSTRUME` | text | camera | camera raw files | camera suggestions of the colour calibrations, Field Illumination, Annotate, Preprocessing if frames are kept apart by it, File Browser |
| `NCOMBINE` | whole number | number of frames combined | Make Master, stacking | Preprocessing, Field Illumination, Annotate, astronomy tools |
| `STACKCNT`, `NSTACK`, `SNAPSHOT` | number | number of frames combined, in files from elsewhere | | Field Illumination, astronomy tools |
| `STACKED` | logical | the image is a stack | | Field Illumination |
| `CALSTAT` | text | steps of the calibration; an `F` in it: divided by a flat | | Field Illumination |

### Object, telescope and time

| Keyword | Type, unit | Meaning | Written by | Read by |
|---|---|---|---|---|
| `OBJECT` | text | name of the target | | Preprocessing |
| `TELESCOP` | text | telescope | | Annotate, File Browser, Preprocessing if frames are kept apart by it |
| `PIERSIDE`, `ROTATOR` | any | side of the pier; angle of the rotator | | Preprocessing if frames are kept apart by them |
| `FOCRATIO` | number | focal ratio of the lens | camera raw files | |
| `DATE-OBS` | text, UTC | start of the exposure | camera raw files, if they give the offset from UTC; stacks: the earliest frame | [epoch](../methods/world-coordinates.md#the-epoch-of-the-observation) of the catalogue stars, [night of a frame](../procedures/preprocess.md#the-night-of-a-frame), Annotate, stacking, File Browser, Frame Review |
| `DATE-LOC` | text, local time | start of the exposure on the clock of the camera | camera raw files; stacks: the earliest frame | night of a frame and File Browser, before `DATE-OBS`; Frame Review, where `DATE-OBS` is missing |
| `MJD-OBS` | number, days | start as a modified Julian date | stacks: the earliest frame | epoch of the catalogue stars, where `DATE-OBS` gives none |
| `DATE-BEG`, `MJD-BEG`, `TIME-OBS` | text or number | start in other forms | stacks: the earliest frame | |
| `DATE-END` | text, UTC | end of the last exposure | stacking, if every frame gives its start and exposure (otherwise removed) | stacking, as the end of a frame that is a stack itself |
| `DATE-AVG`, `MJD-AVG`, `MJD-END`, `TELAPSE` | text or number | middle, end and span of one exposure | | removed from stacks |
| `SITELONG`, `OBSGEO-L`, `LONG-OBS` | number, degrees, east positive | longitude of the site | | night of a frame, where `DATE-LOC` is missing |
| `AIRMASS` | number, 1 or more | airmass | | [Frame Review](../procedures/frame_review.md) and the rules of Preprocessing |
| `CENTALT`, `OBJCTALT` | number, degrees | altitude, for the [airmass](../procedures/frame_review.md#airmass-from-the-altitude) where `AIRMASS` is missing | | the same |
| `FOCTEMP`, `FOCUSTEM` | number, °C | temperature of the focuser; the second where the first is missing | | the same |

A stack gets the start of its earliest frame only if every frame has a `DATE-OBS` that can be read. Otherwise
the start keywords stay as the [header of the result](#images-made-from-other-images) has them. The
difference image of Split Stack has no exposure: `EXPTIME`, `TEXPTIME`, `EXPOSURE`, `DIT` and `DARKTIME` are
removed.

### Colour filters

| Keyword | Type | Meaning | Written by | Read by |
|---|---|---|---|---|
| `BAYERPAT` | text | colours of a raw colour frame: the top row and then the row below, `RGGB`, `BGGR`, `GRBG` or `GBRG` | camera raw files, Calibration, Make Master, defect maps; moved with the pixels by Crop and by the quarter turns and mirrors of Rotate; opening a frame whose file gives the pattern as an element or stores the rows bottom up, and every result made of its pixels | [Debayer](../procedures/debayer.md#the-bayer-pattern), Calibration, Cosmetic Correction, Star Alignment, Drizzle Integration, Preprocessing, Field Illumination, geometry processes, camera suggestions, File Browser |
| `XBAYROFF`, `YBAYROFF` | whole number | columns and rows by which the pattern is moved; missing or not whole: 0 | defect maps, as the dark has them | with `BAYERPAT` |
| `COLORTYP` | text | kind of colour data; counts only where it names a pattern | | camera suggestions |
| `FILTER` | text | filter in front of the camera | [Dual-Band Separation](../processes/dual_band_separation.md): `Ha`, `OIII` | Preprocessing, Combine Channels, filter suggestions, Gradient Removal by Reference, Field Illumination, Match Fields, Narrowband Studio |
| `FILTER_R`, `FILTER_G`, `FILTER_B` | text | filter of the red, green and blue channel | Combine Channels, for a channel made from one image that has `FILTER` | filter suggestions, Match Fields |

A camera raw file with another array gives its letters in `BAYERPAT` as well, such as 36 for an array
of 6 × 6. Debayer refuses it. The suggestions stand in
[Spectral curves](../procedures/spectral_curves.md#suggestions-from-the-header).

Debayer, Drizzle Integration and Star Alignment remove `BAYERPAT` and the offsets from their results,
because the pixels are no longer a mosaic. Reproject to Sky Grid refuses a frame with one channel and
`BAYERPAT`.

### Pointing and pixel scale

What is taken first is explained in
[World coordinates](../methods/world-coordinates.md#the-approximate-pointing).

| Keyword | Type, unit | Meaning | Written by | Read by |
|---|---|---|---|---|
| `RA`, `DEC` | number or text; number: degrees; text `5 35 17.3`: hours for `RA`, degrees for `DEC` | approximate centre | | Plate Solve, catalogue download |
| `OBJCTRA`, `OBJCTDEC` | text, hours and degrees | approximate centre | | the same, where `RA` and `DEC` are missing |
| `FOCALLEN` | number, mm | focal length | camera raw files, if the lens gives its aperture | the same; Annotate, File Browser, Preprocessing if frames are kept apart by it |
| `XPIXSZ`, `YPIXSZ`, `PIXSIZE1`, `PIXSIZE2` | number, µm | size of a pixel, binning included | adapted when an image is resampled, binned, drizzled or debayered as superpixels, and by Star Alignment where [the scale differs](../procedures/star_alignment.md#frames-and-files) | Plate Solve and other uses of the pixel scale; `XPIXSZ` in the File Browser |
| `PIXSCALE`, `SCALE` | number, arcseconds per pixel | scale, used where focal length or pixel size is missing | adapted likewise; removed if the pixels are no longer square, small differences by rounding to whole pixels aside | the same |

### Astrometric solution

[Plate Solve](../procedures/plate_solve.md) writes these keywords. Star Alignment and Reproject
to Sky Grid give their results the solution of the grid they lie on. Processes that move
pixels [adapt it](../methods/world-coordinates.md#when-the-pixels-move). What a value must be and what
is refused stands under
[Which keywords are read](../methods/world-coordinates.md#which-keywords-are-read).

| Keyword | Type, unit | Meaning | Written |
|---|---|---|---|
| `WCSAXES` | whole number | number of axes | 2 |
| `CTYPE1`, `CTYPE2` | text | axes and projection | `RA---TAN`, `DEC--TAN`, with `-SIP` for a distortion |
| `CUNIT1`, `CUNIT2` | text | unit of the axes | `deg` |
| `CRVAL1`, `CRVAL2` | number, degrees | position of the reference point | yes |
| `CRPIX1`, `CRPIX2` | number, pixels | reference pixel; the centre of the first pixel is 1, rows count from the first of the file | yes |
| `CD1_1`, `CD1_2`, `CD2_1`, `CD2_2` | number, degrees per pixel | matrix | yes |
| `PC1_1` to `PC2_2`, `CDELT1`, `CDELT2`, `CROTA2` | number | matrix in older forms | read only |
| `RADESYS` | text | reference system | `ICRS` |
| `RADECSYS` | text | older name of `RADESYS` | read only |
| `EQUINOX` | number, years | equinox | read only; never removed |
| `LONPOLE` | number, degrees | native longitude of the pole | 180 |
| `A_ORDER`, `B_ORDER`, `A_p_q`, `B_p_q` | whole number; number | [distortion](../methods/world-coordinates.md#from-a-pixel-to-the-sky) from pixels to the plane [S5] | with a distortion |
| `AP_ORDER`, `BP_ORDER`, `AP_p_q`, `BP_p_q` | whole number; number | the way back [S5] | with a distortion, if known |
| `WCSNAME`, `LATPOLE`, `CROTA1`, `A_DMAX`, `B_DMAX`, `PVi_j`, `PSi_j` | | | not read; removed with the solution |

An edit of the header can move these keywords, change their comments or remove them all. It cannot
change a part of a solution that Starbench reads.

### Calibration and masters

| Keyword | Type, unit | Meaning | Written by | Read by |
|---|---|---|---|---|
| `PEDESTAL` | number, data numbers of 16 bits | value added to every sample | Calibration with an output pedestal | [Calibration](../procedures/calibration.md#inputs), without its sign, unless another keyword is named |
| `DEFHOT`, `DEFCOLD` | whole number | hot and cold pixels: replaced in a frame, marked in a defect map | Calibration, Cosmetic Correction, defect maps | |
| `DEFNAN` | whole number | defective pixels without a usable neighbour, which became NaN | Calibration, Cosmetic Correction | |
| `SBOVCNT` | whole number, 1 to 16 | number of the following fields | Make Master with an overscan correction | [Calibration](../procedures/calibration.md#inputs) |
| `SBOV00`, `SBOV01` … | text, up to 56 characters | the overscan regions, cut into pieces | the same | the same |
| `BIASMODL` | text | `superbias`: how the master bias was modelled | [superbias](../procedures/masters.md#the-superbias) | replaced by the next superbias |
| `BIASSRC` | text | file name of the master bias it was made from | the same | |
| `NOISEnn` | number, samples from 0 to 1 | noise of the channel | Calibration, Debayer, Integration; measured again by Cosmetic Correction when it removes a line pattern; multiplied with the samples by Match Fields | Integration, Drizzle Integration, Frame Review |
| `MNOISEnn` | number, samples from 0 to 1 | noise measured on the stack itself, beside the noise that follows from the frames in `NOISEnn` | [Integration](../procedures/integration.md#noise-of-the-result); multiplied by Match Fields | |

The fields `SBOV00` and so on, joined in order, are the regions in the form that the setting
[Overscan](../procedures/calibration.md) takes. A master with a wrong count, a missing field or other
regions than the run is refused: "invalid overscan record in the master", "incomplete overscan record
in the master", "the overscan recorded in the master does not match the correction".

Comments count in two cases:

- If the comment of `PEDESTAL` contains "units of the samples", the value is in samples from 0 to 1 and not
  in data numbers.
- If the comment of `EXPTIME`, `EXPOSURE`, `DIT` or `TEXPTIME` begins with "from the property Instrument:", the
  exposure comes from a [property of an XISF file](#exposure-from-xisf-properties). Preprocessing leaves it out
  if properties are switched off.

A **defect map** has the value 1 for a hot pixel, 0.5 for a cold one and 0 elsewhere. On reading, 0.75
and more is hot and 0.25 to 0.75 is cold. A map with one channel holds for every channel of a frame.
Besides `DEFHOT` and `DEFCOLD` it has `IMAGETYP`, `HISTORY`, and `BAYERPAT`, `XBINNING` and `YBINNING`
where the dark has them. A map found in a series of frames has the `BAYERPAT` of the frames and no binning.

### Weights and star signal

[Frame weights](../methods/frame-weights.md) explains the quantities.

| Keyword | Type | Meaning | Written by | Read by |
|---|---|---|---|---|
| `SBWGTnn` | number, 0 or more | [weight](../methods/frame-weights.md#stored-weights) of the channel | weighted copies of Preprocessing; the reader of an XISF file that holds the weights as a property; Debayer passes the weight of the frame to each colour | Integration, Drizzle Integration with stored weights |
| `SSWEIGHT` | number, 0 or more | mean of the weights; alone it holds for every channel | the same | the same |
| `PSFFLXnn` | number | [light of the stars](../methods/frame-weights.md#the-light-of-the-stars), summed | Calibration, Debayer | Integration, Drizzle Integration, Frame Review, Preprocessing |
| `PSFMFLnn` | number | mean light of each star in its ellipse, summed | the same | the same |
| `PSFMSTnn` | number | [restlessness of the background](../methods/frame-weights.md#the-background), $M^*$ | the same | the same |
| `PSFNSTnn` | number | the second measure, $N^*$; may be missing | the same | the same |
| `PSFSGNnn` | whole number | stars counted | the same | the same |
| `PSFSGTYP` | text | profile of the fit, `Moffat4` | the same | the same |

Stacking takes these keywords out of the result, because they describe a single frame.

### Area all frames cover

Integration and Drizzle Integration write `CAREAX`, `CAREAY`, `CAREAW`, `CAREAH`, `CAREANX`, `CAREANY`,
`CAREAFRM` and `CAREAREQ` (whole numbers) and `CAREASHR` (a number above 0 and up to 1). Crop reads
them. Their meaning stands in
[The area all frames cover](../procedures/common_area.md#the-record-in-the-header).

### Colour calibration

[Spectrophotometric Colour Calibration](../processes/spectrophotometric_colour_calibration.md) writes
these, and [Broadband Star Colour](../processes/broadband_star_colour.md) and Dual-Band Separation read
them. All are texts with the identifier of a [spectral curve](../procedures/spectral_curves.md). They
count only if the first six are there.

| Keyword | Curve of |
|---|---|
| `CALWHITE` | the white reference, or `typical_star` |
| `CALSENS` | the sensor |
| `CALFRONT` | the filter in front of all channels |
| `CALRED`, `CALGREEN`, `CALBLUE` | the red, green and blue channel |
| `CALGLASS` | the protective glass; missing means none |

### Flux scale

[Flux Calibration](../processes/flux_calibration.md) writes these. Statistics and Gradient Removal
by Reference read them. The page
[Flux scale](../methods/flux-scale.md#the-keywords) explains them and says
[when they are removed](../methods/flux-scale.md#when-the-scale-is-removed).

| Keyword | Type, unit | Meaning |
|---|---|---|
| `PHOTZP`; colour: `PHOTZP_R`, `PHOTZP_G`, `PHOTZP_B` | number, magnitudes | zero point |
| `PHOTZPER`; `PHZPER_R`, `PHZPER_G`, `PHZPER_B` | number, magnitudes | error of the zero point |
| `PHOTPLAM`; `PHPLAM_R`, `PHPLAM_G`, `PHPLAM_B` | number, ångström | pivot wavelength |
| `PHOTMODE`; `PHMODE_R`, `PHMODE_G`, `PHMODE_B` | text | curves of the channel |
| `PHOTSYS` | text | system of the magnitudes, `AB` |
| `FLUXCAL` | text | `ABSOLUTE` |
| `FLUXCAT` | text | catalogue of the stars |
| `FLUXPSCL` | number, arcseconds per pixel | scale at which the zero points hold; Crop, Resample, Reproject to Sky Grid and Star Alignment [adapt both](../methods/flux-scale.md#when-the-image-is-resampled) to the new pixels |
| `BUNIT` | text | unit of the samples: `Jy/arcsec**2` if they were scaled to it |

### Mosaics and sky surveys

| Keyword | Type, unit | Meaning | Written by | Read by |
|---|---|---|---|---|
| `SKYGRIDA`, `SKYGRIDD` | number, degrees | right ascension and declination of the centre of the [sky grid](../processes/sky_grid_reprojection.md#the-grid) | Reproject to Sky Grid, Join Fields | the same two, Match Fields |
| `SKYGRIDS` | number, arcseconds per pixel | its scale | the same | the same |
| `SKYGRIDR` | number, degrees | its rotation | the same | the same |
| `BMAJ`, `BMIN` | number, degrees | resolution of a survey image: full width at half maximum along the long and the short axis | cutouts of a survey map | [Gradient Removal by Reference](../processes/reference_gradient_removal.md) |
| `BPA` | number, degrees | direction of the long axis | removed from cutouts | |
| `BUNIT` | text | unit of the survey | cutouts of a survey map | |

### Range of the samples and history

| Keyword | Type | Meaning | Written by | Read by |
|---|---|---|---|---|
| `DATAMIN`, `DATAMAX` | number | least and largest sample | multiplied by 1/65535 with the samples of an [image in data numbers](../methods/value-ranges.md#images-in-data-numbers) | |
| `HISTORY` | commentary | what was done to the image | most steps on files, the processes, opening an image in data numbers | Calibration (whether a master is calibrated already), [Field Illumination](../procedures/field_illumination.md#what-the-image-is), camera suggestions |
| `COMMENT`, blank name | commentary | free text | | |

### Names that you choose

- **Weight keyword:** Integration and Drizzle Integration can take the
  [weights](../methods/frame-weights.md#exposure-and-keyword) from any keyword that holds a number.
- **Input pedestal:** Calibration reads `PEDESTAL` or the keyword you name.
- **Keep apart:** Preprocessing [groups frames](../procedures/preprocess.md#how-frames-are-grouped) by any
  further keyword you name. It suggests `OBJECT`, `TELESCOP`, `INSTRUME`, `FOCALLEN`, `PIERSIDE` and
  `ROTATOR`.

### Keywords handed to scripts

A [script](../scripts.md) can ask for the header. Besides many of the keywords above, it gets these by
a field name of their own if the image has them: `OBSERVER`, `PROGRAM`, `FOCNAME`, `LIVETIME`,
`APERTURE`, `CVF`, `FOCUSPOS`, `FOCUSSZ`, `CENTAZ`, `SITELAT`, `SITEELEV`, `PLTSOLVD`, `EXPSTART` and
`EXPEND`. Nothing else in Starbench reads them.

## Example

The header of a stack of 40 frames, made up:

```text
OBJECT  = 'Field 1 '
FILTER  = 'Ha      '
FOCALLEN=                500.0 / [mm]
XPIXSZ  =                 3.76 / [um]
NCOMBINE=                   40 / number of frames combined
EXPTIME =              12000.0 / [s] total exposure time of the frames combined
TEXPTIME=              12000.0 / [s] total exposure time of the frames combined
DIT     =                300.0 / [s] exposure time of each frame
DATE-OBS= '2026-01-01T20:00:00'
DATE-END= '2026-01-01T23:25:00'
NOISE00 =              0.00012
```

`EXPTIME` is the total here. `TEXPTIME` says so, and `DIT` gives the exposure of one frame.

## Images made from other images

An image made from others, such as a channel combination, a stack or the image of the stars alone, gets
its header by these rules:

- **One source** of the same size: every keyword.
- **Several sources:** a keyword that all of them have with the same value, in the order of the first
  source. Numbers are compared as numbers, texts without the blanks at their end. `DATE-OBS` of
  different nights is therefore left out.
- **`RA`, `DEC`, `OBJCTRA`, `OBJCTDEC`:** those of the first source, if all sources have them. They only
  give the plate solver a start.
- **`COMMENT` and `HISTORY`:** entries that all sources have.
- **A colour image from images of one channel** gets neither `FILTER` nor `FILTER_R`, `FILTER_G`,
  `FILTER_B` of its sources, and no `NCOMBINE`.
- **The astrometric solution** follows a [rule of its own](../methods/world-coordinates.md#images-made-from-images).

Masters, Integration and Drizzle Integration differ: they keep the keywords of the first frame or of
the reference frame, except those that the tables above call written or removed. Only the solution
follows the rule.

## Exposure from XISF properties

Some XISF files give the exposure in a property and not in a keyword. The reader then adds a keyword
with the comment "from the property" and the name of the property. A keyword of the file that holds a
usable number is never replaced.

| Property | Becomes |
|---|---|
| `Instrument:FrameExposureTime` | `EXPTIME`, if there is neither `EXPTIME` nor `EXPOSURE`; in a file with `TEXPTIME` it becomes `DIT`, if there is none |
| `Instrument:ExposureTime`, if the one above is missing and there is neither `EXPTIME` nor `EXPOSURE` | `EXPTIME` for a single frame, `TEXPTIME` for a stack |

A file counts as a stack if `NCOMBINE` is above 1. Without `NCOMBINE` it does if its image type is that
of a master. A negative property is ignored. Preprocessing has a setting that leaves properties out.

## Sources

- [S1] IAU FITS Working Group, Definition of the Flexible Image Transport System (FITS), Version 4.0,
  2018. Used for: names, values and comments, the records of the file, the keywords of time and
  coordinates.
- [S2] XISF Version 1.0 Specification, revision 2 (version 1.02, October 2026), sections 11.5.3 and 11.6.
  Used for: the element `FITSKeyword`, the exposure properties.
- [S3] The convention for the row order that Siril and N.I.N.A. document publicly: Siril
  documentation, "Orientation of FITS images",
  https://siril.readthedocs.io/en/stable/file-formats/FITS.html; N.I.N.A. documentation,
  https://nighttime-imaging.eu/docs/master/site/advanced/file_formats/fits/. Used for: `ROWORDER`.
- [S4] ESO, Science Data Products Standard, ESO-044286, issue 8, 2022. Used for: `EXPTIME` and
  `TEXPTIME` of a stack, `DIT`, the keywords of the flux scale.
- [S5] D. L. Shupe et al., The SIP Convention for Representing Distortion in FITS Image Headers, 2005.
  Used for: the keywords of the distortion.
