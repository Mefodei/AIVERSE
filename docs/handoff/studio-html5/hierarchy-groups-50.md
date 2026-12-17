# Studio 5.0 — Hierarchy groups

Open Road Circuit and choose **Owner → type** in Hierarchy. Use the eye or lock on
the first player to hide or exclude its two objects from picking. These controls
apply to the group, independent of individual object controls. A group can still
hide an object whose individual visibility is on. Group flags are editor session
state. They survive edits and history navigation but reset on opening another map.

Open the player group menu and choose **Change owner → Neutral**. Both objects
move, leaving the old group's eye and lock behind. Undo returns them to the
first player in one step. The same operation applies to the current selection
from a selected row, or via a drop on a player or owner header. Use **Change
type** to assign an existing rules type. A row also offers **Select all of this
type** across the map and **Open type in Rules**.

Filtered or project-defined groups affect only the listed document members.
Generated preview rows cannot become map edit targets. Full owner, type and
owner/type groups retain their membership predicates across map edits. The
session validates every canonical ID against the document scope before delegating
a batch to EditorWorldEdit. Duplicate, ambiguous and unknown IDs abort the batch.
No runtime simulation or map schema changes.

See [verification and limitations](../../agent-handoffs/studio-hierarchy-groups-50.md).

[Mac owner menu](captures/mac-hierarchy50-menu.png) ·
[Mac matching trucks](captures/mac-hierarchy50-multiselect.png)
