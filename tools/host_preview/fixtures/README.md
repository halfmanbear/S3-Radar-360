# Heathrow preview map

`heathrow.c3mp` contains map data © [OpenStreetMap contributors](https://www.openstreetmap.org/copyright). The extract is available under the [Open Database License 1.0](https://opendatacommons.org/licenses/odbl/1-0/).

The embedded page’s `buildMap(51.47, -0.45, 10000000, console.log)` generated this file from Overpass data dated 2026-12-27 21:34:50 UTC. All queries succeeded. The 40 km extent in each direction includes lakes, rivers, canals, trunk roads, motorways, towns and airfields. The coastline and administrative border queries returned no matching features.

To refresh it, open the radar web page and run the following in the browser console. Save the downloaded file here and run `python3 scripts/update_readme_images.py` from the repository root. Update the snapshot date above. Normal image generation reads the saved map offline.

```js
const {blob, skipped} = await buildMap(51.47, -0.45, 10000000, console.log)
if (skipped.length) throw Error(skipped.join(", "))
const link = document.createElement("a")
link.href = URL.createObjectURL(new Blob([blob]))
link.download = "heathrow.c3mp"
link.click()
```
