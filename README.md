# ListenBrainz 3

A foobar2000 component to submit the music you listened to to [ListenBrainz](https://listenbrainz.org) or another ListenBrainz compatible scrobble server (for example [Maloja](https://github.com/krateng/maloja)).

This component was originally written by [marc2k3](https://github.com/marc2k3/). This repository is an attempt to preserve the source code of this excellent component and hopefully to revive the development.


## Minimum requirements

`Windows 7` and [foobar2000](https://foobar2000.org) `v1.5` or later. This component is compatible with foobar2000 `v2.0`, both 32 and 64 bit.


## Download & Installation

Download the component archive (`.fb2k-component`) from the [release page](https://github.com/majkinetor/foo_listenbrainz3/releases). Follow the instructions [How to install a component](https://wiki.hydrogenaud.io/index.php?title=Foobar2000:How_to_install_a_component) in the Foobar2000 Wiki.


## What is ListenBrainz?

ListenBrainz keeps track of music you listen to and provides you with insights into your listening habits. For details see:

[https://listenbrainz.org](https://listenbrainz.org)


## Why foo_listenbrainz2?

There is already a component with the original name here: [foo_listenbrainz](https://gitlab.com/ykBuilds/foo_listenbrainz)

In contrast to the above version foo_listenbrainz2 does not block the main thread and does not freeze the UI when submitting. Also, this version submits artist/recording [MBID](https://musicbrainz.org/doc/MusicBrainz_Identifier)s if present in your files. This makes artist/title links on your recent listens page clickable and will lead you to the respective pages on [musicbrainz.org](https://musicbrainz.org)


## Preferences

Enter your [ListenBrainz token](https://listenbrainz.org/profile) and check the other options under
`File > Preferences > Tools > ListenBrainz 3`.

![Preferences](preferences.png)

By default the component submits to the ListenBrainz server using the API root URL `https://api.listenbrainz.org/1` (listens go to `/submit-listens`, love/hate to `/feedback/...`).

If you use another ListenBrainz compatible server, also adjust the API root URL and use a token provided by your server. For [Maloja](https://github.com/krateng/maloja) servers it is `https://{hostname}/apis/listenbrainz/1`. Older settings ending in `/submit-listens` keep working. Love/hate and sync work only with servers that implement the ListenBrainz feedback API.

Now just listen to your music and watch the `Console` for server responses and/or check your recent listens page.

For convenience, submissions can be enabled/disabled via the main `Playback` menu. This option is only available after your token has been set. You can also configure a filter for tracks to never be submitted.


## Love and hate

The `Playback` menu has three commands that send feedback about the playing track to ListenBrainz:

- `ListenBrainz: Love playing track`
- `ListenBrainz: Hate playing track`
- `ListenBrainz: Remove love/hate of playing track`

Love and Hate toggle: loving an already loved track (or a selection where all tracks are loved) removes the love, and the same goes for hate. This uses the locally known status, so sync first if you loved tracks elsewhere. Hold `Shift` while choosing Love or Hate to remove the love or hate instead. This also works on a toolbar button: add the command to the toolbar (right-click the toolbar > `Customize...` > `Main menu` commands), then click to love and Shift+click to unlove.

Right-click tracks in a playlist or the library and use the `ListenBrainz` submenu to love, hate or remove love/hate of the **selected** tracks, sync, or play your loved tracks. In Preferences you can make the toolbar/`Playback` menu commands act on the selected tracks instead of the playing track.

### Love status in playlists

The component keeps your loves/hates locally and syncs them from ListenBrainz at startup (can be turned off in Preferences) or on demand with `ListenBrainz: Sync loves/hates`. They are available as the title formatting field `%lb_feedback%`: `1` = loved, `-1` = hated, empty otherwise. Add a playlist column with for example:

    $ifequal(%lb_feedback%,1,♥,$ifequal(%lb_feedback%,-1,✗,))

Tracks are matched by their `MUSICBRAINZ_TRACKID` (recording MBID) tag.

### Play loved tracks

`ListenBrainz: Play loved tracks` (Playback menu or the right-click submenu) puts all loved tracks from your Media Library into the playlist "ListenBrainz loved" and starts playing it.

Icons for the buttons (`love`, `hate`, `remove`, as `.png` and `.ico`) are installed with the component in its `icons` folder (`%APPDATA%\foobar2000-v2\user-components-x64\foo_lb3\icons`, or the portable install's `profile\user-components...`). In `Customize Buttons...` select the button and use `Change Image...` to pick one. They are also in the repo's [icons](icons) folder.

The track needs a `MUSICBRAINZ_TRACKID` (recording MBID) tag, and a valid token must be set. If it can't be sent (no tag, no token, server error) a popup says why; successes are logged to the `Console`.


## Submissions

The following conditions must be met for a track to be submitted:

- The track must be at least 5 seconds long. Anything shorter or unknown will be ignored.
- Like [Last.fm](https://last.fm), you must listen to at least half the track or 4 minutes - whichever comes first.
- The submission must be enabled when the track begins AND at the time of submission during playback.
- The track must contain `ARTIST` and `TITLE` tags as a bare minimum. Any tracks without them are silently ignored.

These additional tags are sent if present:

- `ALBUM ARTIST`
- `ALBUM`
- `DATE`
- `TRACKNUMBER`
- `TOTALTRACKS`
- `DISCNUMBER`
- `TOTALDISCS`
- `ISRC`
- `MUSICBRAINZ_ARTISTID / MUSICBRAINZ ARTIST ID`
- `MUSICBRAINZ_TRACKID / MUSICBRAINZ TRACK ID`
- `MUSICBRAINZ_ALBUMID / MUSICBRAINZ ALBUM ID`
- `MUSICBRAINZ_RELEASEGROUPID / MUSICBRAINZ RELEASE GROUP ID`
- `MUSICBRAINZ_RELEASETRACKID / MUSICBRAINZ RELEASE TRACK ID`
- `MUSICBRAINZ_WORKID / MUSICBRAINZ WORK ID`
- The track's duration in milliseconds

Note that [foobar2000](https://foobar2000.org) does not support reading track id ([recording](https://musicbrainz.org/doc/Recording)) tags that are written to MP3s as `UFID` by [MusicBrainz Picard](https://picard.musicbrainz.org/).

By default details about the media player ("foobar2000" and version) and the submission client ("foo_listenbrainz2" and component version) will be submitted as well. If you dislike this behavior you can disable it in the preferences.


## Multi-value tag handling

- For artist/work [MBID](https://musicbrainz.org/doc/MusicBrainz_Identifier)s, all values are sent.
- By default, only the first value of any multi-value `ARTIST` tag is sent. This can be changed in the preferences so all values are sent as a comma separated string. Before this option was added in `v1.1.3`, only the first value was sent.
- For all other tags, only the first value is sent.


## Caching of failed submissions

This happens automatically so you don't need to do anything to trigger it. If you're offline or [ListenBrainz](https://listenbrainz.org) is down, the `Console` will report each time a `listen` is cached and the next time you submit a successful `listen`, an attempt will be made to submit all cached entries.


## Limitations

- Currently there is no support for streams or tracks of an unknown length.
- [foobar2000](https://foobar2000.org) does not support reading track id ([recording](https://musicbrainz.org/doc/Recording)) tags that are written to MP3s as `UFID` by [MusicBrainz Picard](https://picard.musicbrainz.org/).


## License

foo_listenbrainz2 is published under the MIT license. See [LICENSE.txt](./LICENSE.txt) for details.
