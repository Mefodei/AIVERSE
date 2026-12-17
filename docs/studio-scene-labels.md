# Scene labels from a Lua extension

Add a function like this one to the project's `editor/extensions.lua` file.

```lua
function scene_gizmos(ctx)
    return {
        {kind="label", x=1, y=0.5, z=3, text="Скала • Café 42", r=1, g=0.25, b=0.86}
    }
end
```

Open the map in Studio's Scene view. The label appears beside its world position.
If the extension returns a different name at the same position, Scene updates it on the next gizmo poll.
The clean export hides editor labels.

The same display rules apply to World Processes labels. The first 64 Unicode code points are shown.
A combining mark counts separately from the letter it modifies. The bundled UI font determines which
characters can be drawn. If the font cannot be loaded, the bitmap fallback shows ASCII and a question
mark for each unsupported code point. Label rendering does not modify the source text or map data.
