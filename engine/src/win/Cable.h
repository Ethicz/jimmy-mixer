#pragma once
// Runs the VB-CABLE driver setup that ships next to the app (VB-Audio's free virtual cable, bundled
// under its donationware terms). Used by the setup guide so nothing has to be installed by hand.
//
// Safety: the setup only runs if Windows confirms its Authenticode signature chains to a trusted root
// and the signer is Vincent Burel (VB-Audio). The file is held open with writes and deletes denied from
// the check until the setup has finished, so it can't be swapped in between. Windows then shows its own
// admin prompt (naming the verified publisher) and its driver trust prompt; we can't and don't skip either.

#include <JuceHeader.h>

namespace jm::win {

enum class CableResult { Installed, Cancelled, Untrusted, Missing, Failed };

/** The bundled VBCABLE_Setup_x64.exe, or a non-existent File if it isn't there. */
juce::File bundledCableSetup();

/** Blocking (waits for the setup to finish): call it off the message thread. `detail` explains failures. */
CableResult installCable(juce::String& detail);

} // namespace jm::win
