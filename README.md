# BrainzLink

foobar2000 component that links your player to [ListenBrainz](https://listenbrainz.org) or a compatible server such as [Maloja](https://github.com/krateng/maloja). 

| Context menu                                                     | Preferences                                                            |
| ---------------------------------------------------------------- | ---------------------------------------------------------------------- |
| <img height="250" alt="Context menu" src="screenshots/menu.png"> | <img height="250" alt="Preferences" src="screenshots/preferences.png"> |

## Features

- **Listen submission** in the background, without blocking the UI, including [MBID](https://musicbrainz.org/doc/MusicBrainz_Identifier)s so your listens link to MusicBrainz.
- **Offline cache**: failed listens are stored and resubmitted later.
- **Love / hate** the playing or selected tracks from the `Playback > ListenBrainz` menu, a toolbar button or the right-click `ListenBrainz` submenu. Repeating it removes it; Shift+click removes.
- **Sync** your loves/hates from ListenBrainz at startup or on demand.
- **`%lb_feedback%`** title formatting field to show love status in playlists.
- **Love tag**: optionally keep loves/hates in a file tag (`LBLOVE`), so they survive without the server.
- **Play loved tracks**: builds a "ListenBrainz loved" playlist from your Media Library and plays it.
- **Skip filter**: a query for tracks never to submit.
- **Custom server** support via the API root URL.

## Requirements and installation

Windows 7 and [foobar2000](https://foobar2000.org) v1.5 or later, 32 or 64 bit.

Download the `.fb2k-component` from the [releases](https://github.com/majkinetor/foo_brainzlink/releases) and [install it](https://wiki.hydrogenaud.io/index.php?title=Foobar2000:How_to_install_a_component). Remove other ListenBrainz components if you have them to avoid double submissions.

## Preferences

`File > Preferences > Tools > BrainzLink`

- **User Token**: from your [ListenBrainz settings](https://listenbrainz.org/settings/) (the `Get token` link).
- **API root URL**: `https://api.listenbrainz.org/1` by default. For Maloja use `https://{hostname}/apis/listenbrainz/1`. Love/hate and sync need a server that implements the ListenBrainz feedback API.
- **Enable submission**: also toggled from the `Playback` menu once a token is set.
- Multi-value `ARTIST`, Media Library only, client details and the skip query control what is submitted.
- **Love / hate**: make the commands act on the selection instead of the playing track, sync at startup, and also save love/hate in a file tag.

## Love and hate

Commands, in the `Playback > ListenBrainz` menu and the right-click `ListenBrainz` submenu:

| Command              | Does                                                              |
| -------------------- | ----------------------------------------------------------------- |
| Love / Hate          | Sends love or hate; on an already loved/hated track removes it    |
| Remove love/hate     | Clears the feedback                                               |
| Sync loves/hates     | Downloads your loves/hates from ListenBrainz                      |
| Play loved tracks    | Fills and plays the "ListenBrainz loved" playlist                 |
| Write love/hate tags | Writes synced loves/hates to the file tag of Media Library tracks |

Tracks need a `MUSICBRAINZ_TRACKID` tag. Errors are shown in a popup; successes go to the `Console`.

For a toolbar button, add the command under `Customize...` > `Main menu`, then set its image from the component's `icons` folder (`love`, `hate`, `remove`), also in this repo's [icons](icons).

### File tag

With `Also save in file tag` on, every love/hate you send is also written to the files, in the tag named there (`LBLOVE` by default): `1` loved, `-1` hated, removed otherwise. `%lb_feedback%`, the toggle and Play loved tracks fall back to this tag for tracks the server knows nothing about, including tracks without an MBID. Tags are never uploaded.

Sync never writes tags. To write all your loves/hates at once, sync, then run `Write love/hate tags`; it lists the files that will change, with the current and new tag value, and updates them on `Update File Tags`.

### Playlist column

Show love status in a playlist column:

    $ifequal(%lb_feedback%,1,♥,$ifequal(%lb_feedback%,-1,✗,))

## Submission rules

- The track is at least 5 seconds long and has `ARTIST` and `TITLE`
- You listened to half of it or 4 minutes, whichever comes first
- Submission was enabled at start and at submission time
- Streams and tracks of unknown length are not submitted

Also sent when present: album artist, album, date, track/disc numbers and totals, ISRC, the MusicBrainz artist, track, album, release group, release track and work IDs, and the duration. Artist and work MBIDs send all values; `ARTIST` sends the first value unless set otherwise; other tags send the first value.

## Notes

- Based on [foo_listenbrainz2](https://github.com/phw/foo_listenbrainz2)
- License: [MIT](LICENSE.txt)
