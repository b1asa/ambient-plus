// SPDX-License-Identifier: GPL-3.0-or-later
// Reads the QR code in each PNG named on the command line with macOS's Vision framework; prints one line per file:
// the text found (newlines as \n), or "-" when none. Used by test/qr_read_check.py when zbarimg isn't installed.
import Foundation
import Vision

for path in CommandLine.arguments.dropFirst() {
    var found = "-"
    let request = VNDetectBarcodesRequest()
    request.symbologies = [.qr]
    let handler = VNImageRequestHandler(url: URL(fileURLWithPath: path), options: [:])
    if (try? handler.perform([request])) != nil, let r = request.results?.first, let s = r.payloadStringValue {
        found = s.replacingOccurrences(of: "\n", with: "\\n")
    }
    print(found)
}
