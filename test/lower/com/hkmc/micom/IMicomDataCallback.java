// SPDX-License-Identifier: GPL-3.0-or-later
package com.hkmc.micom;

/** The listener SpeedSign is, for test/lower_emulator_test.sh. The number is made up: SpeedSign has to find it. */
public interface IMicomDataCallback {
    void onEvent(byte from, byte high, byte low, byte[] data);

    abstract class Stub {
        static final int TRANSACTION_onEvent = 41;
    }
}
