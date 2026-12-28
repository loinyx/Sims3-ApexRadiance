# Plants & Grass and Storms & Tornadoes: history

Chronological record of investigations and design decisions. Newest entries at the bottom. The current behaviour is
described in [features/living-world.md](../features/living-world.md).

### 2026-12-27: brought in from the stand-alone mod

**Context:** both features come from TS3Plants3D 8.3 by @LoneCorp, an ASI with its own Direct3D hooks, an INI file and a script
package.

**Finding:** the leaf cards turn to the camera in the vertex shader, by three products with the view matrix. A copy of the shader
without them holds the cards still; crossed layers fill them, but a plant still looks like paper from above. Models grown
at the cards' own places keep the plant's shape and the game's lighting. A lower blade density, a map of the ground redrawn only
as the camera moves, and coarser models far away keep the grass and the trees affordable.

**Outcome:** kept, as two features on the shared hook registry. The INI file became settings, the model files one compressed pack.
Three lupin pictures turned out to be custom content and were left out of the pack.

### 2026-12-27: what a storm may damage

**Context:** the first versions broke windows and appliances where a tree fell, and could bring several tornadoes in one rain.

**Finding:** broken windows left holes the household could not mend, and several tornadoes took the event's weight away.

**Outcome:** rejected. Only roofs, siding and trees are damaged, one tornado comes at a time, and a cleanup crew or *Repair all*
puts everything right.
