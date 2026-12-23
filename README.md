# BrainzLink

foobar2000 component that links your player to [ListenBrainz](https://listenbrainz.org) or a compatible server such as [Maloja](https://github.com/krateng/maloja), and to [MusicBrainz](https://musicbrainz.org).

| Context menu                                                     | Preferences                                                            | MusicBrainz collections                                                            |
| ---------------------------------------------------------------- | ---------------------------------------------------------------------- | ---------------------------------------------------------------------------------- |
| <img height="250" alt="Context menu" src="screenshots/menu.png"> | <img height="250" alt="Preferences" src="screenshots/preferences.png"> | <img height="250" alt="MusicBrainz collections" src="screenshots/collections.png"> |

## Features

- **Listen submission** in the background, without blocking the UI, including [MBID](https://musicbrainz.org/doc/MusicBrainz_Identifier)s so your listens link to MusicBrainz.
- **[Internet radio](#internet-radio)**: submits the songs a station announces, when turned on.
- **Offline cache**: failed listens are stored and resubmitted later. A listen ListenBrainz refuses as malformed is dropped alone, with the server's reason in the console; the rest are kept. A refused user token is reported once, and the cache waits until the token changes.
- **Love / hate** the playing or selected tracks from the `Playback > ListenBrainz` menu, a toolbar button or the right-click `ListenBrainz` submenu. Repeating it removes it; Shift+click removes.
- **Sync** your loves/hates from ListenBrainz at startup or on demand.
- **`%lb_feedback%`** title formatting field to show love status in playlists.
- **Love tag**: optionally keep loves/hates in a file tag (`LBLOVE`), so they survive without the server.
- **Play loved tracks**: builds a "ListenBrainz loved" playlist from your Media Library and plays it.
- **Skip filter**: a query for tracks never to submit.
- **Custom server** support via the API root URL.
- **[Open on MusicBrainz](#open-on-musicbrainz)**: the recording, release, release group or artist of the playing or selected tracks.
- **[MusicBrainz collections](#collections)**: add and remove tracks, show them with `%mb_collections%`, browse and play them in a panel.
- **[Tag files](#tag-files)**: match a mixed selection to MusicBrainz releases and review tag changes before saving.
- **[Add release to MusicBrainz](#add-release-to-musicbrainz)**: opens the release editor filled in from an album's tags.

## Requirements and installation

Windows 7 and [foobar2000](https://foobar2000.org) v1.5 or later, 32 or 64 bit.

Download the `.fb2k-component` from the [releases](https://github.com/majkinetor/foo_brainzlink/releases) and [install it](https://wiki.hydrogenaud.io/index.php?title=Foobar2000:How_to_install_a_component). Remove other ListenBrainz components if you have them to avoid double submissions.

To try changes not yet released, take `foo_brainzlink-Release.fb2k-component` from the [latest build](https://github.com/majkinetor/foo_brainzlink/actions/workflows/build.yml?query=branch%3Amain+is%3Asuccess) (needs a GitHub login).

## Preferences

`File > Preferences > Tools > BrainzLink > ListenBrainz`

- **User Token**: from your [ListenBrainz settings](https://listenbrainz.org/settings/) (the `Get token` link).
- **API root URL**: `https://api.listenbrainz.org/1` by default. For Maloja use `https://{hostname}/apis/listenbrainz/1`. Love/hate and sync need a server that implements the ListenBrainz feedback API.
- **Enable submission**: also toggled from the `Playback` menu once a token is set.
- Multi-value `ARTIST`, Media Library only, client details and the skip query control what is submitted.
- **Send as tags the values of**: off by default. Sends every value of the named file tags (`GENRE` by default; separate names with `,` or `;`) as the listen's ListenBrainz tags. **split on** (`,;/` by default) splits a value such as `Rock; Pop` or `Rock/Pop` into separate tags at each of its characters; empty keeps values whole.
- **Internet radio: submit songs played for at least N seconds**: off by default, 60 seconds. See [Internet radio](#internet-radio).
- **Radio listen tags**: tags sent with every radio listen, `radio` by default; separate them with `,` or `;`. Empty sends none.
- **Split title-only songs on the first " - "**: off by default. For stations (often Ogg) that send `Artist - Title` as the title alone; the station name is never split.
- **Love / hate**: make the commands act on the selection instead of the playing track, sync at startup, and also save love/hate in a file tag.

### MusicBrainz preferences

`File > Preferences > Tools > BrainzLink > MusicBrainz`

| Setting                             | Does                                                                                                                                       |
| ----------------------------------- | ------------------------------------------------------------------------------------------------------------------------------------------ |
| Server                              | `musicbrainz.org`, `beta.musicbrainz.org`, `test.musicbrainz.org (sandbox)` or `Custom`                                                    |
| Custom URL                          | The server for `Custom`; shown only for `Custom`                                                                                           |
| Client ID, Client secret            | Shown only for `Custom`: an installed application you register on that server                                                              |
| Sign in... / Finish sign-in         | Opens the MusicBrainz authorize page; paste the code it shows and click `Finish sign-in`                                                   |
| Sign out                            | Same button once signed in: forgets the account and its cached collections; the code row shows again                                       |
| Sync collections at startup         | Syncs collections when foobar2000 starts                                                                                                   |
| Sync now                            | Syncs collections and shows the result below the buttons                                                                                   |

## Love and hate

Commands, in the `Playback > ListenBrainz` menu and the right-click `ListenBrainz` submenu:

| Command              | Does                                                              |
| -------------------- | ----------------------------------------------------------------- |
| Love / Hate          | Sends love or hate; on an already loved/hated track removes it    |
| Remove love/hate     | Clears the feedback                                               |
| Sync loves/hates     | Downloads your loves/hates from ListenBrainz                      |
| Skip hated tracks    | On/off: skips a hated track when playback reaches it; a track you pick to play is not skipped |
| Play loved tracks    | Fills and plays the "ListenBrainz loved" playlist                 |
| Write love/hate tags | Writes synced loves/hates to the file tag of Media Library tracks |

Tracks need a `MUSICBRAINZ_TRACKID` tag. Errors are shown in a popup; successes go to the `Console`.

For a toolbar button, add the command under `Customize...` > `Main menu`, then set its image from the component's `icons` folder (`love`, `hate`, `remove`), also in this repo's [icons](icons).

### File tag

With `Also save in file tag` on, every love/hate you send is also written to the files, in the tag named there (`LBLOVE` by default): `1` loved, `-1` hated, removed otherwise. `%lb_feedback%`, the toggle and Play loved tracks fall back to this tag for tracks the server knows nothing about, including tracks without an MBID. Tags are never uploaded.

Sync never writes tags. To write all your loves/hates at once, sync, then run `Write love/hate tags`; it lists the files that will change, with the current and new tag value, and updates them on `Update File Tags`.

### Playlist column

Show love status in a playlist column:

    $ifequal(%lb_feedback%,1,🧡,$ifequal(%lb_feedback%,-1,💔,))

## MusicBrainz

Commands are in the `Playback > MusicBrainz` menu (playing track, or the selection when nothing plays) and the right-click `MusicBrainz` submenu (selection).

### Open on MusicBrainz

The `Open` submenu (`Recording`, `Release`, `Release group`, `Artist`, `Label`) opens the page from the `MUSICBRAINZ_TRACKID`, `MUSICBRAINZ_ALBUMID`, `MUSICBRAINZ_RELEASEGROUPID`, `MUSICBRAINZ_ARTISTID` or `MUSICBRAINZ_LABELID` tag. A track without it opens a search by its title, album, artist or label (`LABEL`, else `PUBLISHER`). `MUSICBRAINZ_LABELID` isn't written by Picard by default; a plugin such as Label Variables adds it. At most 10 pages open at once.

### Collections

Sign in first in the [preferences](#musicbrainz-preferences). Recording and release collections are supported, public and private; a track belongs to a recording collection by its `MUSICBRAINZ_TRACKID` and to a release collection by its `MUSICBRAINZ_ALBUMID`.

| Command                    | Does                                             |
| -------------------------- | ------------------------------------------------ |
| Add to collection > name   | Adds the selected tracks' recordings or releases |
| Remove from collection > … | Lists only collections holding a selected track  |
| Sync collections           | Downloads your collections and what they hold    |
| Sync new collections       | Downloads only the collections not synced yet    |

Only recording and release collections are synced; the log names the others it skips.

To follow a public collection of another editor, click `Follow...` in the panel and paste its link or MBID, e.g. `https://musicbrainz.org/collection/c09b0b62-ba4a-419c-8c2f-f0a01379d33d`. It syncs with yours, and the `Owner` column shows whose it is. Followed collections are read-only: they are not offered in `Add to collection` or `Remove from collection`. Right-click one and choose `Unfollow` to drop it.

Show the collections of a track in a playlist column or the status bar with `%mb_collections%`, e.g. `EH Player, Nice tracks`.

#### Collections panel

<img width="700" alt="MusicBrainz collections panel" src="screenshots/collections.png">

Add `MusicBrainz collections` to the layout (Default UI: `Utility` elements; Columns UI: `Panels`). It lists your collections with how many of their items are in the Media Library, and the items of the selected one.

- **Filter**: `All`, `Available locally` or `Missing`. The `Local` column marks missing items.
- **Search**: shows the collections whose name or items match all the words typed, and in the selected one the matching items (all of them when its name matches). Case is ignored.
- **Sort**: click a column header to sort ascending, again for descending, a third time for the MusicBrainz order. The sort is kept.
- **Play** or double-click a collection: fills its own playlist, `MB: <collection name>`, with the local tracks and plays it. Double-click an item to start there, or a missing one to open it on MusicBrainz.
- Right-click a collection: `Play`, `Send to playlist`, `Open on MusicBrainz`, `Sync`, `Sync new collections`, `Delete...`. Right-click an item: `Play`, `Open on MusicBrainz`, `Remove from collection`.
- `New...` and `Delete...` open the MusicBrainz website, where collections are created and deleted; sync afterwards (`Sync new collections` fetches just the new one).

### Tag files

Select files and choose **MusicBrainz > Tag files...**. Tagged releases load automatically. Select a group on the left, a file in the middle and a release track on the right. **Next issue** finds unmatched files.

- **Search** looks up releases or recordings. Double-click a result to load its edition. **More** gets another page. Use **Raw release query** for [field searches](https://musicbrainz.org/doc/MusicBrainz_API/Search#Release) or **Release group ID** to compare editions.
- **Load MBID / URL** loads a release from the search box. **Stop** discards pending results. **Refresh all** reloads linked groups and resets their matches and decisions.
- **Match / swap** assigns the highlighted track. **Split file** starts a group. To move a file, enter a group number in the value box below the diff and click **Move to group**.
- Choose **Standard tags**, **IDs only** or **Fill missing**. Select a field to keep, replace, edit or remove it for the file, release or batch. Separate multiple values with a vertical bar. **All tags** includes unchanged fields.
- **Preview rule** applies a destination tag and a [title formatting expression](https://wiki.hydrogenaud.io/index.php?title=Foobar2000:Title_Formatting_Reference) to proposed tags across the batch. Try `YEAR` and `$year(%date%)`. Use **Rules** to inspect variables, edit an existing rule or add another destination. Rules run in order for this window. Use `%original_title%` for the file title and `%mb_title%` for the release track title. Clear an expression and preview again to remove that rule. Explicit decisions take priority.
- **Save checked files** writes reviewed changes across groups. Unmatched tracks, streams and nonzero subsongs are skipped. Conflicting MP3 recording identifiers block saving. Reopen externally changed files for a fresh comparison.

### Add release to MusicBrainz

`Add release to MusicBrainz...` on the selected tracks, or `Add release to MusicBrainz from playlist...` in the `Playback` menu for the active playlist, opens the MusicBrainz release editor in the browser, filled in from the tags: album, album artist, date, label, catalog number, barcode, type, status, language, script, and one medium per `DISCNUMBER` with track titles, lengths, artists and recording MBIDs. Check it and submit it on the website.

The tracks must be of one album. Tracks already tagged with one release offer to open it instead.

### Log

`Playback > MusicBrainz > Log` shows what the MusicBrainz features did, with times: sign-in and token renewal, each sync (collections found, their sizes, how many items are in the Media Library, how long it took), every request to MusicBrainz with its status and duration, waits when the server is busy, the Media Library index and collection changes. `Copy` copies the selection, or everything when nothing is selected. Sign-in, sync results and errors also go to the console.

## Submission rules

- The track is at least 5 seconds long and has `ARTIST` and `TITLE`
- You listened to half of it or 4 minutes, whichever comes first
- Submission was enabled at start and at submission time
- Streams and tracks of unknown length are not submitted, except [internet radio](#internet-radio) songs

Also sent when present: album artist, album, date, track/disc numbers and totals, ISRC, the MusicBrainz artist, track, album, release group, release track and work IDs, and the duration. Artist and work MBIDs send all values; `ARTIST` sends the first value unless set otherwise; other tags send the first value.

### Internet radio

With `Internet radio` on, each song a station announces is shown as playing now on ListenBrainz and submitted once you have heard it for the set number of seconds. Paused time does not count.

- The station must send the artist and title
- Announcements without both (the station name, jingles, ads) are skipped and logged in the console; the song's time stops meanwhile, so a song that comes back after a jingle is not sent twice
- The Media Library only setting does not apply; the skip query does
- The stream URL and the station name are sent with the listen

## Notes

- Based on [foo_listenbrainz2](https://github.com/phw/foo_listenbrainz2)
- License: [MIT](LICENSE.txt)
