---
name: docs
description: Write or change foo_listenbrainz2's user docs (README.md, CHANGELOG.md) and audit them for drift. Use whenever a change touches the README or changelog, a feature or preference needs documenting, or the docs need a consistency check.
---

# Docs

This skill is the procedure. The rules are elsewhere, and only there:

- [Standard 12](../../../dev/agents/STANDARDS.general.md#standard-12): the shape, the writing, where things go.
- The Markdown standards [5](../../../dev/agents/STANDARDS.general.md#standard-5), [8](../../../dev/agents/STANDARDS.general.md#standard-8), [9](../../../dev/agents/STANDARDS.general.md#standard-9) and [11](../../../dev/agents/STANDARDS.general.md#standard-11).

Read them before writing. A rule you find missing goes into the standard, not here.

**Where things go**: [README.md](../../../README.md) is for people who install and use the component (requirements, installation, preferences, behavior). [CHANGELOG.md](../../../CHANGELOG.md) records what changed per release. Build and development notes go in a `DEVELOP.md`, created when first needed and linked from the README.

## Writing or changing the README

1. **Read the whole README**, not only the part you change: what went stale anywhere in it is fixed in the same change.
2. **Check names in the source or the running component** (preference labels, menu entries, context-menu commands, minimum versions), never from memory.
3. **Write it**: a new feature or preference gets documented in the same change that adds it, and a line in the changelog's unreleased section.
4. **Detail that doesn't belong in the README moves to `DEVELOP.md`**, with a link from the README when a user might need it.
5. **Keep `preferences.png` true**: when the preferences page changes, say the screenshot needs updating if you can't retake it.
6. **Align tables** you touched so their columns line up.

## Auditing

1. Read the README against the source: every preference, command and requirement it names still exists, and every user-facing one is documented.
2. To see what drifted since a known-good point, diff the docs and the source since then (`git diff <commit> -- README.md CHANGELOG.md src`).
3. Fix the drift. Report the older backlog and ask before working through it, since that rewrites the docs at once.
