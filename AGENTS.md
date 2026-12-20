# foo_listenbrainz2

Read [dev/agents/AGENTS.general.md](dev/agents/AGENTS.general.md) first, every session. Where it and this file differ, this file wins.

ListenBrainz 2 is a foobar2000 component (C++, built against the `foobar2000-sdk` submodule) that submits listens to ListenBrainz or a compatible scrobble server such as Maloja. See [README.md](README.md).

## Test builds

Whenever CI builds a change for an issue, comment on that issue with a direct link to the `foo_brainzlink-Release.fb2k-component` artifact of that run (`https://github.com/majkinetor/foo_brainzlink/actions/runs/<run>/artifacts/<id>`, from `gh api repos/majkinetor/foo_brainzlink/actions/runs/<run>/artifacts`), with the commit it was built from. Do it for every new build, not only the first.
