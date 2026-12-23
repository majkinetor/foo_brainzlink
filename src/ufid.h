#pragma once

// Picard writes an MP3's recording MBID only to the ID3 UFID frame ("http://musicbrainz.org"), which
// foobar2000 does not show as a tag. These read it from the file and remember it by the track's
// release track MBID (MUSICBRAINZ_RELEASETRACKID), so code that sees only file_info can find it.
namespace lbz::ufid
{
	// The recording MBID read from the file of the track with this file_info, or nullptr. Any thread.
	std::string file_id(const char* path);
    const char* recording_for(const file_info& info);
	// Reads the track's UFID now if it may have one not read yet; true when one was found. Any thread.
	bool learn(const metadb_handle_ptr& track);
}
