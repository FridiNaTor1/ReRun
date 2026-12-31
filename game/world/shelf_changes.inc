// Per mode in active order. Xbox to HD position differences in 1/32,
// PS2 rounding mask, Xbox personal weapon bit and exceptional turns.
constexpr Offset kDS1Flags[] = {
    {0, -1, -1, 6, false},
    {-1, -1, 0, 3, false},
    {-1, 0, -1, 5, false},
    {501, 39, -28, 2, true},
    {-1, 0, 0, 1, false},
    {-1, 0, -1, 5, false},
};
constexpr Offset kDS1Race[] = {
    {-1, -1, -1, 7, false},
    {2906, -4798, -575, 1, true},
    {-6348, 3249, 1145, 3, false},
    {-6811, -3496, -903, 7, false},
    {645, -929, -750, 7, true},
    {-1112, 738, 244, 7, false},
    {-6143, -130, 181, 7, false},
};
constexpr Offset kDS1Smacks[] = {
    {0, -1, -1, 6, false},
    {0, 0, -1, 4, false},
    {-949, 401, -6, 7, false},
    {465, -407, 34, 6, true},
    {0, 0, -1, 4, true},
    {0, -1, 0, 2, false},
    {0, 0, -1, 4, false},
};
constexpr Shelves kDS1[] = {{kDS1Flags, 6, 6}, {kDS1Race, 7, 4}, {kDS1Smacks, 7, 7}};
constexpr Offset kDS2Flags[] = {
    {12784, -4403, 145, 5, false},
    {8683, -2570, -804, 7, true},
    {7130, 1766, 36, 0, false},
    {-7546, 4364, -22, 1, false},
    {-10093, 5173, 788, 6, false},
    {-7184, -709, -14, 6, false},
    {-5462, -2869, -45, 6, true},
    {-3041, -3370, -85, 6, false},
};
constexpr Offset kDS2Race[] = {
    {-1, 0, 0, 1, false},
    {258, 105, -41, 3, false},
    {4267, -2129, -160, 1, false},
    {-5910, -2752, -83, 4, false},
    {-6714, 2449, -75, 2, false},
    {-5556, 1972, -73, 2, false},
    {-2559, 1898, -65, 2, true},
    {-500, -235, 9, 2, false},
};
constexpr Offset kDS2Smacks[] = {
    {-1, 0, 0, 1, false},
    {1706, -2090, -28, 3, true},
    {3070, -1526, 93, 7, false},
    {-11813, 4791, -127, 6, false},
    {-8770, 859, 834, 6, false},
    {-3801, 1944, -47, 6, false},
    {89, -1626, -4, 6, false},
    {-165, 1401, 31, 6, true},
};
constexpr Shelves kDS2[] = {{kDS2Flags, 8, 6}, {kDS2Race, 8, 5}, {kDS2Smacks, 8, 5}};
constexpr Offset kDS4Flags[] = {
    {5399, 1257, -1396, 0, false},
    {6909, -6189, -878, 5, false},
    {372, -3209, 45, 1, false},
    {1096, 7057, 1084, 5, true},
    {-5678, 1621, 1343, 6, false},
    {-1784, 2748, -32, 4, false},
    {-3895, -1410, -221, 4, true},
};
constexpr Offset kDS4Race[] = {
    {11028, -628, -1550, 5, false},
    {8081, 1255, 193, 5, true},
    {-7714, 521, 1595, 1, false},
    {-2379, 1695, -1090, 2, true},
    {-3027, 3880, -216, 2, false},
    {-5573, 1927, -453, 2, false},
    {-4513, 8374, 671, 2, false},
    {-85, 49, 25, 2, false},
};
constexpr Offset kDS4Smacks[] = {
    {5381, 1319, -1412, 0, false},
    {-3274, -4446, -183, 1, true},
    {8168, 1178, 198, 5, false},
    {-6209, 2080, 1344, 6, false},
    {-1767, 2759, -35, 4, false},
    {2409, -8370, -848, 5, false},
    {-875, -1205, 5, 5, true},
};
constexpr Shelves kDS4[] = {{kDS4Flags, 7, 6}, {kDS4Race, 8, 4}, {kDS4Smacks, 7, 6}};
constexpr Offset kJG1Flags[] = {
    {0, -1, 0, 2, false},
    {0, -1, -1, 6, true},
    {261, -988, -1, 6, false},
    {2522, -1028, 386, 3, false},
    {-2184, -2305, -429, 4, true},
    {0, 0, -1, 4, false},
};
constexpr Offset kJG1Race[] = {
    {-521, 462, -13, 7, true},
    {-839, 650, 934, 4, false},
    {-3440, 588, -158, 1, false},
    {-4093, 4541, 329, 3, false},
    {1351, -5036, -438, 2, false},
    {2773, -3595, -352, 2, false},
    {2650, -5818, -450, 2, true},
    {191, 332, -26, 2, false},
};
constexpr Offset kJG1Smacks[] = {
    {-3223, -570, -1211, 6, false},
    {-606, -739, 102, 3, false},
    {1533, 4984, 1225, 6, false},
    {3916, -4836, -466, 6, true},
    {1060, 3423, -312, 1, true},
    {-902, -3533, 1380, 3, false},
    {-2431, -836, 1346, 3, false},
};
constexpr Shelves kJG1[] = {{kJG1Flags, 6, 5}, {kJG1Race, 8, 5}, {kJG1Smacks, 7, 6}};
constexpr Offset kJG2Flags[] = {
    {1928, -64, -29, 6, false},
    {3415, 2130, 0, 0, false},
    {-282, -4469, 4, 3, false},
    {-3061, -348, 630, 3, true},
    {-9844, 197, 662, 3, true},
    {95, -507, -19, 3, false},
    {-8305, 2165, 658, 3, false},
};
constexpr Offset kJG2Race[] = {
    {1266, -2149, -29, 5, false},
    {-4259, 374, 310, 2, false},
    {3493, 2764, 0, 1, false},
    {7820, -1303, -310, 1, false},
    {5905, 836, -768, 1, true},
    {703, -804, 0, 1, true},
    {8741, 1452, -605, 1, false},
    {-1061, 1663, 8, 1, false},
};
constexpr Offset kJG2Smacks[] = {
    {5760, 1894, -768, 1, false},
    {5017, -2513, -28, 2, true},
    {-4207, 728, 18, 6, false},
    {-8098, 2161, 658, 3, false},
    {-4995, -236, 662, 3, false},
    {-1, -1, 0, 3, false},
    {-9869, 293, 662, 3, true},
};
constexpr Shelves kJG2[] = {{kJG2Flags, 7, 4}, {kJG2Race, 8, 3}, {kJG2Smacks, 7, 4}};
constexpr Offset kJG3Flags[] = {
    {6976, 260, 812, 3, false},
    {1843, -1316, 12, 6, true},
    {-2473, -1058, -101, 2, true},
    {-1652, 1933, -803, 6, false},
    {-2032, -6050, 155, 4, false},
    {-3215, -1659, 181, 4, false},
    {-103, 24, -12, 4, false},
    {-4878, -4849, 109, 4, false},
};
constexpr Offset kJG3Race[] = {
    {1215, -4534, 272, 7, false},
    {-850, -2283, -294, 7, true},
    {4693, -2177, 14, 2, false},
    {5342, 2203, 6, 3, true},
    {4314, 4821, -41, 3, false},
    {306, 4277, 60, 3, false},
    {-2210, 1943, 70, 3, false},
    {-877, -32, 99, 3, false},
};
constexpr Offset kJG3Smacks[] = {
    {2036, 1489, -201, 6, false},
    {4713, -3053, 44, 2, true},
    {-1372, 1973, 73, 6, true},
    {0, -1, 0, 2, false},
    {-3074, -1583, 182, 4, false},
    {-1465, 4690, -226, 1, false},
    {-3470, -1245, -58, 1, false},
};
constexpr Shelves kJG3[] = {{kJG3Flags, 8, 5}, {kJG3Race, 8, 4}, {kJG3Smacks, 7, 6}};
constexpr Offset kSP1Flags[] = {
    {-5312, 7237, 197, 7, false},
    {-195, 4609, 1283, 2, false},
    {-3112, -5629, 91, 6, false},
    {2929, -1583, 114, 3, false},
    {110, -2918, 275, 5, false},
    {-2139, -3933, 375, 1, false, 0x00000000u, 0xfbb4b7efu},
    {6788, -6049, -924, 1, true, 0x00000000u, 0xfbb4b7efu},
    {-1374, 2690, 132, 1, true, 0x00000000u, 0xfbb4b7efu},
};
constexpr Offset kSP1Race[] = {
    {-6499, -2755, 87, 0, false},
    {1831, -4578, 13, 5, false},
    {3355, 6765, 120, 2, false},
    {604, 747, 194, 0, false},
    {-449, -4366, 225, 0, false},
    {13937, 3711, -20, 0, false},
    {9756, -1393, 253, 0, true},
    {120, 5161, 8, 0, true},
    {5980, -7755, 246, 0, false},
    {-531, -1201, 247, 0, false},
    {3141, -7785, 248, 0, false},
    {8588, -6170, 202, 0, false},
    {6096, 2355, 240, 0, false},
    {3296, 2381, 241, 0, false},
};
constexpr Offset kSP1Smacks[] = {
    {0, -1, 0, 2, false},
    {-3073, -2904, 112, 6, false},
    {-455, -1330, 186, 4, false},
    {203, -1586, 110, 3, false},
    {-1199, -558, 276, 5, false},
    {-674, -1461, 371, 1, false, 0xf9c00000u, 0xfbb4b7efu},
    {12396, 1187, 104, 1, true, 0x00000000u, 0xfbb4b7efu},
    {-1427, 2623, 132, 1, true, 0x00000000u, 0xfbb4b7efu},
};
constexpr Shelves kSP1[] = {{kSP1Flags, 8, 6}, {kSP1Race, 14, 4}, {kSP1Smacks, 8, 6}};
constexpr Offset kSP2Flags[] = {
    {12165, 2543, -962, 7, false},
    {-1718, 3894, -45, 2, false},
    {3171, 2310, -95, 2, false},
    {2109, -3842, 220, 6, false},
    {-2274, -31, 80, 7, true},
    {-486, -6503, 1246, 5, false},
    {8436, -4027, -363, 7, false},
};
constexpr Offset kSP2Race[] = {
    {673, 1053, -103, 6, false},
    {-3620, 3013, 317, 6, false},
    {-863, -856, 173, 7, false},
    {3949, -2018, 217, 6, true},
    {4088, -452, 130, 6, false},
    {5587, -6327, -85, 6, true},
};
constexpr Offset kSP2Smacks[] = {
    {-2123, -2039, 1566, 5, true},
    {1429, -8445, -150, 6, false},
    {-2134, 3839, -156, 5, false},
    {5312, -1606, 10, 7, false},
    {-1737, 3945, -124, 0, false},
    {13464, 2980, -1153, 6, false},
    {7839, 4807, -1205, 6, false},
    {107, 42, -15, 6, true},
};
constexpr Shelves kSP2[] = {{kSP2Flags, 6, 7}, {kSP2Race, 6, 4}, {kSP2Smacks, 8, 6}};
constexpr Offset kSP3Flags[] = {
    {0, 0, 0, 0, true},
    {-68, -1317, 64, 6, false},
    {0, 0, 0, 0, false},
    {-143, -747, 0, 2, false},
    {-4932, 517, 0, 1, false},
    {1308, 2079, 1340, 7, false},
    {-1, -1, -1, 7, true},
    {-1741, -1867, 1275, 7, false},
};
constexpr Offset kSP3Race[] = {
    {0, 0, 0, 0, true},
    {2118, -4767, 43, 5, false},
    {-5410, -2405, -160, 2, false},
    {-4592, 2468, 0, 0, false},
    {-2467, 4439, 0, 0, false},
    {1401, 3894, 0, 0, true},
    {-463, 2834, 0, 0, false},
    {-1656, -1362, 0, 0, false},
};
constexpr Offset kSP3Smacks[] = {
    {-355, 226, 508, 4, true},
    {-2731, -1951, 160, 3, false},
    {67, -2223, -65, 0, false},
    {-2691, -412, -96, 5, false},
    {-291, 2898, 160, 3, false},
    {1307, 1864, 0, 3, false},
    {0, 0, -29, 0, true},
    {-1, -1, 0, 3, false},
};
constexpr Shelves kSP3[] = {{kSP3Flags, 8, 6}, {kSP3Race, 8, 4}, {kSP3Smacks, 8, 8}};
constexpr Offset kTR1Flags[] = {
    {10192, 1670, 943, 1, true, 0x00000000u, 0xf274d7cau},
    {4438, 1039, 505, 7, false, 0xcce00000u, 0x0014b000u},
    {-4337, 413, -406, 6, false, 0x00000000u, 0x1bb53c6eu},
    {1240, 2216, 284, 2, false, 0x00000000u, 0x19d52c67u},
    {6578, -2950, 709, 3, true},
    {1157, -2999, 434, 3, false},
    {-233, -241, -1, 3, false},
};
constexpr Offset kTR1Race[] = {
    {-6058, -686, -1088, 2, true},
    {-4457, 328, -433, 7, true, 0x00000000u, 0xf7b4c3dfu},
    {10254, 1669, 943, 1, false, 0x00000000u, 0xf274d7cau},
    {6817, 3880, 910, 2, false, 0x00000000u, 0x19d52c67u},
    {839, 106, 97, 2, false, 0x00000000u, 0x19d52c67u},
    {-4453, -498, -206, 2, false, 0x00000000u, 0x19d52c67u},
    {-4953, 3094, -653, 2, false, 0x00000000u, 0x19d52c67u},
};
constexpr Offset kTR1Smacks[] = {
    {-211, 1682, -612, 1, false, 0x00000000u, 0xf274d7cau},
    {-1254, -521, -121, 7, false},
    {-744, 2177, -1, 6, true, 0x00000000u, 0x1bb53c6eu},
    {6486, 1552, 910, 2, false, 0x00000000u, 0x19d52c67u},
    {9353, 145, 1218, 3, false},
    {6578, -2950, 710, 3, false},
    {1090, -2880, 408, 3, false},
    {-1, -1, 0, 3, true},
};
constexpr Shelves kTR1[] = {{kTR1Flags, 7, 5}, {kTR1Race, 7, 4}, {kTR1Smacks, 8, 5}};
constexpr Offset kTR2Flags[] = {
    {-1091, 7633, -78, 2, true},
    {-7860, -1212, -360, 3, false},
    {-8187, -6571, -203, 2, false},
    {2742, -2039, 445, 7, false},
    {-7067, 695, 226, 2, true},
    {656, -441, -27, 2, true},
    {-3087, 1737, 395, 2, false},
    {-341, 2786, -51, 2, false},
};
constexpr Offset kTR2Race[] = {
    {-2628, 1395, -353, 2, true},
    {-2226, 2082, -184, 2, false},
    {-5455, -4695, -201, 1, false},
    {-4142, -4071, 247, 1, false},
    {-2251, 152, -67, 3, true, 0x00000000u, 0xd0366b41u},
    {325, 1203, -25, 3, false, 0x00000000u, 0xd0366b41u},
    {2570, 2866, -285, 3, false, 0x00000000u, 0xd0366b41u},
    {3791, -818, -443, 3, false, 0x00000000u, 0xd0366b41u},
};
constexpr Offset kTR2Smacks[] = {
    {-6480, 1958, -372, 3, false},
    {-2069, -2773, 1, 7, false},
    {0, -1, -1, 6, false},
    {-7583, -2877, 335, 7, false},
    {-7044, 690, 228, 2, true},
    {6, 5421, 32, 2, true},
    {612, -551, -20, 2, false},
};
constexpr Shelves kTR2[] = {{kTR2Flags, 8, 5}, {kTR2Race, 8, 5}, {kTR2Smacks, 7, 5}};
constexpr Offset kTR3Flags[] = {
    {5159, 145, -258, 0, true},
    {-5611, 945, 24, 0, false},
    {-4485, 3325, 203, 6, false},
    {3239, 3383, 155, 6, false},
    {3065, -221, -43, 6, false},
    {0, -1, -1, 6, false},
};
constexpr Offset kTR3Race[] = {
    {0, -1, 0, 2, true},
    {413, -741, -94, 4, false},
    {4074, -2360, -84, 5, true},
    {4197, 2747, 12, 3, false},
    {1126, 3517, 29, 3, false},
    {-1818, 3134, 29, 3, false},
    {-16, -1104, -126, 3, false},
};
constexpr Offset kTR3Smacks[] = {
    {5183, 213, -255, 1, true},
    {3171, 1982, 198, 0, true, 0x00000000u, 0x18751c61u},
    {-5236, 4392, 135, 6, false},
    {-3966, -3275, -172, 1, false},
    {-189, -3335, -133, 1, false},
    {-1, 0, 0, 1, false},
    {-4930, -313, 6, 1, false},
};
constexpr Shelves kTR3[] = {{kTR3Flags, 6, 4}, {kTR3Race, 7, 4}, {kTR3Smacks, 7, 4}};
constexpr Layout kLayouts[] = {
    {0x51fdc898u, kDS1},
    {0x4433b472u, kDS2},
    {0x7ee8a927u, kDS4},
    {0x6c931e1cu, kJG1},
    {0x574430a6u, kJG2},
    {0x342f4e38u, kJG3},
    {0xb0620bc9u, kSP1},
    {0x4549228eu, kSP2},
    {0x328352acu, kSP3},
    {0x3588d294u, kTR1},
    {0x2aab0186u, kTR2},
    {0xf0b55c9fu, kTR3},
};
