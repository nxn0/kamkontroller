#!/usr/bin/env python3
import importlib
import os
import pathlib
import sys
import unittest


def platform_suite():
    if sys.platform == "win32":
        return "windows"
    if sys.platform == "darwin":
        return "macos"
    if sys.platform.startswith("linux"):
        return "linux"
    raise RuntimeError(f"End-to-end tests are not configured for {sys.platform}")


def main():
    if len(sys.argv) != 2:
        raise SystemExit("usage: run.py <path-to-kamkontroller>")
    app = pathlib.Path(sys.argv[1]).resolve()
    if not app.is_file():
        raise SystemExit(f"Application executable does not exist: {app}")
    os.environ["KAM_E2E_APP"] = str(app)
    suite_name = platform_suite()
    print(f"Running KamKontroller {suite_name} end-to-end suite", flush=True)
    suite = importlib.import_module(f"test_{suite_name}")
    platform_tests = unittest.TestSuite()
    for test_name in dir(suite):
        test_class = getattr(suite, test_name)
        if (
            isinstance(test_class, type)
            and issubclass(test_class, unittest.TestCase)
            and test_class.__module__ == suite.__name__
        ):
            platform_tests.addTests(
                unittest.defaultTestLoader.loadTestsFromTestCase(test_class)
            )
    result = unittest.TextTestRunner(verbosity=2).run(platform_tests)
    raise SystemExit(0 if result.wasSuccessful() else 1)


if __name__ == "__main__":
    main()
