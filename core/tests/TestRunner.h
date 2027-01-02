#pragma once

#include <QObject>

#include <initializer_list>

namespace Tests {

// A home and a temporary directory of this process's own, gone with it. Test
// processes running side by side would otherwise share them: QStandardPaths'
// test mode keeps what the tests save in ~/.qttest, and some tests look at what
// is left in the temporary one. First thing in main(). Windows goes by other
// variables: there ctest runs these tests one at a time.
void useThrowawayHome();

// Runs the tests, all of them or the part ctest asks for
// (cloudmus_add_tests() in core/CMakeLists.txt); returns main()'s exit code.
//   --only <Class>   the one class
//   --part <i>/<n>   every n-th test, from the i-th (1…n), of each class; the rows
//                    of a test with data count as tests
// The rest of the arguments are QtTest's.
int runTests(std::initializer_list<QObject* (*)()> tests, int argc, char** argv);

} // namespace Tests
