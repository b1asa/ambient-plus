// SPDX-License-Identifier: GPL-3.0-or-later
package com.hkmc.micom;

/** The part of the car's raw data service that SpeedSign uses, for test/lower_emulator_test.sh. The numbers are made up:
 *  SpeedSign has to find them. */
public interface IMicomDataService {
    boolean registerCallback(String tag, byte cid, IMicomDataCallback callback);
    boolean unregisterCallback(String tag, byte cid, IMicomDataCallback callback);

    abstract class Stub {
        static final int TRANSACTION_registerCallback = 23;
        static final int TRANSACTION_unregisterCallback = 29;
    }
}
