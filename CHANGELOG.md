## v1.2.0

### Features

1. Internet radio listens ([#17](https://github.com/majkinetor/foo_brainzlink/issues/17))
   - `Internet radio: submit songs played for at least N seconds` in `Preferences > Tools > BrainzLink > ListenBrainz`, off by default
   - Each song a station announces is sent as playing now, then as a listen once heard long enough; announcements without artist and title are skipped
   - Sent with the station name, the stream URL and the `Radio listen tags` (`radio` by default)
2. File tags as ListenBrainz listen tags ([#18](https://github.com/majkinetor/foo_brainzlink/issues/18))
   - `Send as tags the values of` (`GENRE` by default) sends file tag values as listen tags; `split on` (`,;/`) splits a value into several
3. Public MusicBrainz collections of other editors ([#19](https://github.com/majkinetor/foo_brainzlink/issues/19))
   - `Follow...` in the collections panel takes a collection link or MBID; followed collections sync with yours and are read-only; right-click `Unfollow` drops one
   - `Owner` column; sync progress in pages; big collections open instantly
4. Skip hated tracks ([#21](https://github.com/majkinetor/foo_brainzlink/issues/21))
   - On/off in the `ListenBrainz` menus; a track you pick to play is not skipped

### Fixes

1. Crash while syncing MusicBrainz recording collection ([#16](https://github.com/majkinetor/foo_brainzlink/issues/16))
2. Listens name BrainzLink as their submission client
3. Love tag update error for missing playlist files ([#20](https://github.com/majkinetor/foo_brainzlink/issues/20))

## v1.1.0
1. MusicBrainz collections and links ([#13](https://github.com/majkinetor/foo_brainzlink/issues/13))
   - `Playback > MusicBrainz` and right-click `MusicBrainz` menus: open the recording, release, release group or artist on MusicBrainz, or a search when the MBID tag is missing
   - Sign in to musicbrainz.org, beta, the test server or a custom server in `Preferences > Tools > BrainzLink > MusicBrainz`
   - Recording and release collections, public and private: sync at startup or on demand, `Sync new collections` for just the new ones, `Sync` in the panel for just the selected one, add and remove the selected tracks
   - `%mb_collections%` title formatting field with the collections of a track
   - `MusicBrainz collections` panel for the Default UI and Columns UI: collections with how much of them is in the Media Library, their items, filter, search, sortable columns; play a collection as its own `MB: <name>` playlist
   - A release counts as in the Media Library when its MBID matches in any letter case, or when another edition of the album (same release group) is there
   - `Add release to MusicBrainz...` opens the release editor filled in from an album's tags
   - `Playback > MusicBrainz > Log` shows sign-in, syncs, requests and collection changes
2. MP3s tagged by Picard: the recording MBID is read from the file's UFID frame, which foobar2000 does not show, so love/hate, listens and collections work without a `MUSICBRAINZ_TRACKID` tag

## v1.0.0
- Renamed to "BrainzLink"; the DLL is now `foo_brainzlink.dll` (remove the old ListenBrainz 2 component to avoid double submissions)
- Love, hate or remove love/hate of the playing track on ListenBrainz from the `Playback` menu or a toolbar button (Shift+click removes); a popup explains when it could not be sent
- Preferences: "Get token" link next to the user token
- Right-click `ListenBrainz` submenu: love, hate or remove love/hate of the selected tracks, sync, play loved tracks
- `%lb_feedback%` title formatting field (1 loved, -1 hated) for showing love status in playlists; loves/hates are synced from ListenBrainz at startup or on demand
- `ListenBrainz: Play loved tracks` builds the "ListenBrainz loved" playlist from the Media Library and plays it
- Preferences: toolbar/menu commands can act on the selected tracks instead of the playing track
- Preferences: "API URL" is now "API root URL" (e.g. `https://api.listenbrainz.org/1`); old values ending in `/submit-listens` still work
- Optional love/hate file tag (`LBLOVE`), written on send or with `Write love/hate tags`, which lists the files to change (current and new value) before updating them
- `Sync loves/hates` run from a menu ends with a summary: loves/hates on ListenBrainz and how many match Media Library tracks (and recordings), and how many have no file
- Love and hate toggle: repeating it on an already loved/hated track removes it
- Preferences: tidier layout (Server, Submission and Love / hate groups)
- Toolbar icons for love, hate and remove in the component's `icons` folder

## v1.5.0
- Allow setting a custom ListenBrainz compatible server URL (like e.g. Maloja) (#18, @subjut)

## v1.4.0
- The submitted listening time is now set to start of playback of the submitted track
- Submit cached listens on application start
- Submit duration as milliseconds
- Fix submission of `discnumber`, `totaldiscs`, `totaltracks` and `tracknumber` as integers (#12, @redactedscribe)
- Fixed submitting "foo_listenbrainz2" for `submission_client` (#13, @redactedscribe)
- Options: Change label of enable option to "Enable submission"
- Cleanup of dark mode code (@marc2k3)

## v1.3.2
- Fixed display of label for submit client info option
- Smaller DLL size due to changes in dark mode support with latest foobar2000 SDK

## v1.3.1
- Fixed packaging not including all files (missing x64 binaries and license files), issue #4.

## v1.3.0
- Provide a unified package including 32 and 64 bit version of this component.
- Submit `duration` of listened audio.
- Replaced submission of non-standard `listening_from` with `media_player`, `media_player_version`, `submission_client` and `submission_client_version`.
- Add preference to disable submission of the above client details.
- The additional information is also submitted for "playing now" notifications.

## v1.2.0
- Support foobar2000 v2.0 dark mode
- 64-bit build for foobar2000 v2.0
- Fixed help URL in preferences dialog

## v1.1.3
- Add a new `Preference` for sending all `ARTIST` tags if they're multi-value. Previous versions always sent the first value only and this remains the current default.

## v1.1.2
- Add toggle to `Playback` menu to enable/disable submissions. It will only be available after a token has been set.
- Restore skip track by query option. Note that previous settings are not remembered and custom queries will need setting again.

## v1.1.1
- Removed option to skip submitting tracks by query.
- Tracks must be at least 5 seconds long to count.
- Add support for submitting work `MBID`s.
- Add support for submitting multi-value artist/work `MBID`s.
- Sets `listening_from` to `foobar2000`.

## v1.1.0
- Add caching support for when `ListenBrainz` is down or you are offline. It all happens automatically, check the `foobar2000` `Console` for messages.
- Use foobar2000 SDK http client and add better error reporting.

## v1.0.0
- Initial release.
