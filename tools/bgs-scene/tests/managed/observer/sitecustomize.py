"""Opt-in verification instrumentation, NOT a product runtime dependency.

MAIN stages this directory outside the research workspace. Only the owned
Python launch environment puts it on PYTHONPATH. Native's explicit environment
does not propagate it to Godot. No environment values are recorded.
"""
import os

if os.environ.get('BGS_SCENE_ORIGIN_CONFIG'):
    from origin_observer import start_from_environment
    start_from_environment()
