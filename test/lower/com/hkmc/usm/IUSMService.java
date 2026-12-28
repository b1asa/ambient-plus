// SPDX-License-Identifier: GPL-3.0-or-later
package com.hkmc.usm;

/** The part of the car's settings service that LowerLight uses, for test/lower_emulator_test.sh. The numbers are made up:
 *  they differ between cars, and LowerLight has to find them. */
public interface IUSMService {
    void setDualLight_Speed(int v);
    void setDualLight_Color(int v);
    void setDualLightALL(int kind, int r, int g, int b);
    int getDualLight_Mode();
    int getDualLight_Color();
    int getDualLight_Speed();
    int getDualLight_BottomRed();
    int getDualLight_BottomGreen();
    int getDualLight_BottomBlue();

    abstract class Stub {
        static final int TRANSACTION_setDualLight_Speed = 21;
        static final int TRANSACTION_setDualLight_Color = 34;
        static final int TRANSACTION_setDualLightALL = 57;
        static final int TRANSACTION_getDualLight_Mode = 61;
        static final int TRANSACTION_getDualLight_Color = 62;
        static final int TRANSACTION_getDualLight_Speed = 63;
        static final int TRANSACTION_getDualLight_BottomRed = 64;
        static final int TRANSACTION_getDualLight_BottomGreen = 65;
        static final int TRANSACTION_getDualLight_BottomBlue = 66;
    }
}
