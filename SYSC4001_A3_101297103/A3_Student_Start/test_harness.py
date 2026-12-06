#!/usr/bin/env python3
"""Convenient entry point for the public Assignment 3 tests."""

from pathlib import Path
import runpy

runpy.run_path(str(Path(__file__).resolve().parent / "test_harness" / "run_tests.py"),
               run_name="__main__")
