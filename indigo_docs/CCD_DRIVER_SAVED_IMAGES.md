# Saving images from the camera driver

Revision: 09.12.2026 (draft)

Author: **Rumen G. Bogdanovski**

e-mail: *rumenastro@gmail.com*

## Configuring camera driver to save image copies

In INDIGO, saving images from the camera driver is controlled by two separate properties of the camera device:

* **CCD_UPLOAD_MODE** - It controls what to do with the acquired images. There are three items:
	- **CLIENT** - do not save local copy, just provide it to the client
	- **LOCAL** - save it locally and do not provide it to the client
	- **BOTH** - save it locally and provide it to the client

	To enable saving image copies by the driver one of **LOCAL** or **BOTH** items should be "ON".

* **CCD_LOCAL_MODE** - This property sets the path and the file name template of the driver saved copy of the image. It has four items:
	- **DIR** - the directory where the image will be saved. It does not have to exist: it is accepted when it can be created, and it is created, with any missing parent folders, when the first image is saved. A sandboxed build creates no folders, there **DIR** must be an existing writable folder.
	- **PREFIX** - the file name prefix or the file name template. There are two ways to provide the filename template. The first is the legacy, INDI style, where you can provide a prefix and a file number placeholder. The second is more complex with various placeholders. The image format extension is automatically appended. A DSLR image saved in the camera's own format gets the lower case extension of the camera file name, cut to 15 characters including the dot; a file name without an extension saves without one, and the PTP driver saves such a camera file with ".bin", except for Canon cameras: there the PTP driver rejects a camera file without an extension and saves nothing. A ".bin" file is a camera file whose name had no extension, saved as the camera delivered it; its format is unknown. The Imager Agent lists it for download.
	- **OBJECT** - the object name %o expands to this value.
	- **SUBDIR** - an optional subfolder template relative to **DIR**, see [Subfolders](#subfolders). Empty (the default) saves into **DIR**.

In client-server setup the camera driver saved images are saved on the server. In this context "LOCAL" stands for local for the server and the clients can access them through the INDIGO Imager Agent.

Saved images and videos can also be downloaded or deleted over HTTP through the server, see [Downloading saved files over HTTP](SERVER_FILE_ACCESS.md).

## Legacy file name templates

The legacy file name templates come as INDI standard heritage. Here **PREFIX** item is in format "image_XXX" or "image_XXXX", where "image" is a string literal and "XXX" or "XXXX" suffix is a placeholder for the file number.

### Examples

1. The first FITS image with **PREFIX** = "m31_XXX" will be saved as "m31_001.fits"

2. The second Nikon raw image with **PREFIX** = "m57_XXXX" will be saved as "m57_0002.nef"

## INDIGO style file name templates

INDIGO file name templates support a number of placeholders starting with "%" character, which will be expanded to different image properties in the file name. If "%" is present in the **PREFIX** INDIGO placeholder format is assumed and X-es in the suffix will not be replaced with with the file number.

### Valid placeholders:
* **%o** - will be expanded to the object name in **CCD_LOCAL_MODE.OBJECT**

* **%M** - will be expanded to the MD5 sum of the first 5kb of the file content. It can be used to provide unique file names and to check if the file is already downloaded by the client.

* **%E** or **%nE** - will be expanded to the exposure time. If "n" is provided it will be used as the number of digits after the decimal point.

* **%T** or **%nT** - expands to the target sensor temperature in &deg;C as an integer. If "n" is provided it will be used as the number of digits after the decimal point (capped to 5). Expands to "NA" if the cooler is not available or not enabled.

* **%t** or **%nt** - expands to the current sensor temperature in &deg;C as an integer. If "n" is provided it will be used as the number of digits after the decimal point (capped to 5). Unlike **%T** it does not depend on the cooler; it expands to "NA" if the camera does not report the sensor temperature.

* **%F** - expands to the frame type: "Light", "Bias", "Dark" etc.

* **%D**, **%-D** or **%.D** - expands to the date in formats respectively: YYYYMMDD, YYYY-MM-DD or YYYY.MM.DD

* **%H**, **%-H** or **%.H** - expands to the local time in formats respectively: HHMMSS, HH-MM-SS or HH.MM.SS

* **%N**, **%-N** or **%.N** - expands to the date of the session night in formats respectively: YYYYMMDD, YYYY-MM-DD or YYYY.MM.DD. It is the local date moved back by 12 hours, so the images taken before noon get the date of the previous evening and all images of one night get the same date.

* **%d**, **%-d** or **%.d** - expands to the UTC date in formats respectively: YYYYMMDD, YYYY-MM-DD or YYYY.MM.DD

* **%h**, **%-h** or **%.h** - expands to the UTC time in formats respectively: HHMMSS, HH-MM-SS or HH.MM.SS

* **%J** - expands to the UTC date and time in format YYYY-MM-DD-HHMM_s, where "s" is the tens digit of the seconds (0 to 5), for example "2022-10-29-2238_4" at 22:38:45 UTC.

* **%C** - expands to the filter name: "R", "G", "B", "Ha", "OIII" etc. This placeholder reads *FILTER* keyword set in the **CCD_FITS_HEADERS** property, if not set it will expand to "nofilter". INDIGO Imager Agent sets this keyword if filer wheel is selected.

* **%nS** - expands to the sequential number of the file with the same name. Where 'n' is the number of digits used to represent the number and can be in the range [1, 5].

* **%I** or **%nI** - expands to the next sequential number by scanning existing files with matching prefix and extension, finding the highest number, and adding 1. The **prefix** is everything in the template before **%I**/**%nI** (after removing the directory path), and the **extension** is the file extension including the dot. For example, in template "M42_%3I_Light.fits", the prefix is "M42_", the extension is ".fits", and existing files "M42_001_Light.fits", "M42_005_Light.fits" would result in "M42_006_Light.fits". Unlike **%nS**, it handles gaps in sequences, guaranteeing higher numbers always mean newer files. Only the **first** occurrence of **%I**/**%nI** in the template performs the directory scan; any subsequent occurrences are replaced by `1` zero-padded to n digits (e.g. `%3I` → `001`). 'n' specifies the number of digits with zero-padding in range [1-5], defaulting to 3 when omitted.

* **%G** - expands to gain

* **%O** - expands to offset

* **%R** - expands to resolution

* **%B** - expands to binning

* **%P** - expands to focuser position

### Examples

1. FITS file with **TEMPLATE** = "m31_%-D_%.H_MDSum_%M" can expand to "m31_2022-10-29_22:38:45_MDSum_71f920fa275127a7b60fa4d4d41432a3.fits"

1. The third XISF image in Ha with **TEMPLATE** = "Triangulum_Galaxy_%C_%3S" will expand to "Triangulum_Galaxy_Ha_003.xisf"

1. The first Dark frame in FITS format with 300s exposure at -10&deg;C with **PREFIX** = "%F_%1Es_%TC_%2S" will expand to "Dark_300.0s_-10C_01.fits"

1. Files with **TEMPLATE** = "NGC7000_%C_%3I.fits" and filter "Ha". If existing files are "NGC7000_Ha_001.fits", "NGC7000_Ha_002.fits", "NGC7000_Ha_005.fits", the next file will be "NGC7000_Ha_006.fits" (skipping the gap at 003-004).

1. Files with **TEMPLATE** = "NGC7000_%3I_%C.fits" and existing files are "NGC7000_001_Ha.fits", "NGC7000_002_Ha.fits". When we change the filter to SII, the next file will be "NGC7000_003_SII.fits" because "%C" is between "%3I" and ".fits", so it is neither part of the **prefix** nor the **extension**.


## Subfolders

**DIR** is the storage root, **SUBDIR** chooses a folder below it, for example one folder per object or per task. The image is saved into **DIR** followed by the expanded **SUBDIR**; missing folders are created when the image is saved, and **CCD_IMAGE_FILE.FILE** reports the full path.

* "/" (or "\\") separates folders. Repeated and trailing separators are dropped and the value is stored with "/".
* The placeholders of the file name template are expanded, except **%nS**, **%I** and **%M**, which count or describe files and are not allowed in a folder name. "XXX" is not replaced.
* In a folder name every character other than ASCII letters, digits, space and `-_.()[]{}+=@#$%&!~^` becomes "_", both in the text of **SUBDIR** and in the values inserted by placeholders: **SUBDIR** "obj:a/M,31" saves into "obj_a/M_31". **CCD_LOCAL_MODE.SUBDIR** keeps the value as it was set (with "/" as separator). A "/" or "\\" in a value inserted by a placeholder, for example an object name "M/31", becomes "_" too, so a value never adds a folder level. A folder name a value leaves empty is dropped, and a folder name "." or ".." made by a value becomes "_" or "__".
* An absolute path, a drive letter, a leading separator, a "." or ".." folder name and the placeholders **%nS**, **%I** and **%M** are refused: **CCD_LOCAL_MODE** goes to **ALERT** and nothing of the request is applied.
* **%I** numbers the images of the folder they are saved into.
* **SUBDIR** is not persistent: the configuration is saved with an empty **SUBDIR** and loading the configuration clears it, so after a restart images go to **DIR** again.
* The folder and the file name of one image are expanded at the same time, so the date and time placeholders of **SUBDIR** and **PREFIX** always agree.
* A sandboxed build creates no folders, it ignores **SUBDIR**: the item is cleared and a message says so.

### Example

With **DIR** = "/data/", **SUBDIR** = "%-D/%o", **OBJECT** = "M 31" and **PREFIX** = "%F_%3I", the first light frame of 9 December 2026 in FITS format is saved as "/data/2026-12-09/M 31/Light_001.fits".

## Downloading images saved by the driver
Files saved by the camera driver are available for download from the INDIGO Imager Agent. There are four properties that must be used:

* **AGENT_IMAGER_DOWNLOAD_IMAGE** is a BLOB property containing the requested image data updated when image download is requested.

* **AGENT_IMAGER_DOWNLOAD_FILES** property provides a list of the files available for download in the folder pointed by **CCD_LOCAL_MODE.DIR** and in its subfolders (at most 4 folders deep, hidden folders excluded). A file in a subfolder is listed by its path relative to **CCD_LOCAL_MODE.DIR** with "/" as separator, for example "M31/M31_001.fits"; this relative name is also the file name used by **AGENT_IMAGER_DOWNLOAD_FILE** and **AGENT_IMAGER_DELETE_FILE**. The first item is **REFRESH**. Setting it to "ON" refreshes the file list. Next items are files available for download. Setting any item to "ON" will provide the file content in  **AGENT_IMAGER_DOWNLOAD_IMAGE** property for download.

	A file is listed only when its last extension is, case sensitive, one of the formats the camera driver saves (for example "fits", "xisf", "jpeg", "cr2", "nef" or "bin"; "photo.jpg" and "IMG_1.PEF" are not listed). AppleDouble files (names starting with "._"), files of zero size and files whose relative name has 128 or more characters are not listed, and the list stops at 4095 files. The list is rebuilt by **REFRESH**, by a change of **CCD_LOCAL_MODE.DIR**, after streaming and after a deleted file; a frame the camera saves under **DIR** is added to it without a rescan. Frames saved outside the current **DIR** are not listed. The full rules are in the Imager agent section of [PROPERTIES.md](PROPERTIES.md#imager-agent).

* **AGENT_IMAGER_DOWNLOAD_FILE** - another way to download a remote file is by setting **FILE** item of this property to the file name. This way the data will be provided in **AGENT_IMAGER_DOWNLOAD_IMAGE** property.

* **AGENT_IMAGER_DELETE_FILE** - when **FILE** item of this property is set to a file name the file will be removed from the file system and removed from **AGENT_IMAGER_DOWNLOAD_FILES** list. The folders the deleted file leaves empty are removed too, up to but not including **CCD_LOCAL_MODE.DIR**.

### Example workflow: Download file and remove it from server
1. We have the file list available for download in **AGENT_IMAGER_DOWNLOAD_FILES**:
	```
	-> AGENT_IMAGER_DOWNLOAD_FILES = OK
	-> AGENT_IMAGER_DOWNLOAD_FILES.REFRESH = OFF
	-> AGENT_IMAGER_DOWNLOAD_FILES.M16_2022-10-30_Light_001.fits = OFF
	-> AGENT_IMAGER_DOWNLOAD_FILES.M16_2022-10-30_Light_002.fits = OFF
	-> AGENT_IMAGER_DOWNLOAD_FILES.M16_2022-10-30_Light_003.fits = OFF
	-> AGENT_IMAGER_DOWNLOAD_FILES.M16_2022-10-30_Light_004.fits = OFF
	-> AGENT_IMAGER_DOWNLOAD_FILES.M16_2022-10-30_Light_005.fits = OFF
	```
2. We request download of "M16_2022-10-30_Light_001.fits" by sending **AGENT_IMAGER_DOWNLOAD_FILES** property change request:
	```
	<- AGENT_IMAGER_DOWNLOAD_FILES.M16_2022-10-30_Light_001.fits = ON
	```
3. We receive property update of **AGENT_IMAGER_DOWNLOAD_FILES** and **AGENT_IMAGER_DOWNLOAD_IMAGE**
	```
	-> AGENT_IMAGER_DOWNLOAD_FILE = OK
	-> AGENT_IMAGER_DOWNLOAD_FILES = OK
	-> AGENT_IMAGER_DOWNLOAD_IMAGE = OK
	-> AGENT_IMAGER_DOWNLOAD_IMAGE.IMAGE = <M16_2022-10-30_Light_001.fits DATA>
	```
4. Now as we have the image and we have saved it locally, we want to remove it from the server. We need to send **AGENT_IMAGER_DELETE_FILE** change request:
	```
	<- AGENT_IMAGER_DELETE_FILE.FILE = "M16_2022-10-30_Light_001.fits"
	```
5. After that the file is deleted and we receive:
	```
	-> AGENT_IMAGER_DELETE_FILE = OK
	-> AGENT_IMAGER_DOWNLOAD_FILES = OK
	-> AGENT_IMAGER_DOWNLOAD_FILES.REFRESH = OFF
	-> AGENT_IMAGER_DOWNLOAD_FILES.M16_2022-10-30_Light_002.fits = OFF
	-> AGENT_IMAGER_DOWNLOAD_FILES.M16_2022-10-30_Light_003.fits = OFF
	-> AGENT_IMAGER_DOWNLOAD_FILES.M16_2022-10-30_Light_004.fits = OFF
	-> AGENT_IMAGER_DOWNLOAD_FILES.M16_2022-10-30_Light_005.fits = OFF
	```

Alternatively we can request image download by using **AGENT_IMAGER_DOWNLOAD_FILE** property. In this case we need to replace the request in step 2. with:
```
<- AGENT_IMAGER_DOWNLOAD_FILE.FILE = "M16_2022-10-30_Light_001.fits"
```

### Error handling
For clarity we show only the "good weather" scenario in the example above. In case of an error the failed property update request will result in **ALERT** property state.

For example, if we request removal of the non existing file "M16_2022-10-30_Light_006.fits", the AGENT_IMAGER_DELETE_FILE property state will be set to **ALERT**:
```
<- AGENT_IMAGER_DELETE_FILE.FILE = "M16_2022-10-30_Light_006.fits"
-> AGENT_IMAGER_DELETE_FILE = ALERT
```
Similarly, if we want to download the same non existing file it will result in **ALERT**:
```
<- AGENT_IMAGER_DOWNLOAD_FILE.FILE = "M16_2022-10-30_Light_006.fits"
-> AGENT_IMAGER_DOWNLOAD_FILE = ALERT
```

Clear skies!
