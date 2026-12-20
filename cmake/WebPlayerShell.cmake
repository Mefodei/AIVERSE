# Only the standalone player has these stable filenames. The static stager
# removes both links before splitting index.data and handling isolation.
function(aiverse_web_player_shell source output)
    file(READ "${source}" html)
    set(hints [=[<link data-aiverse-raw rel="preload" href="index.wasm" as="fetch" crossorigin="anonymous">
<link data-aiverse-raw rel="preload" href="index.data" as="fetch" crossorigin="anonymous">]=])
    string(REPLACE "<head>" "<head>\n${hints}" html "${html}")
    file(CONFIGURE OUTPUT "${output}" CONTENT "${html}" @ONLY)
endfunction()
