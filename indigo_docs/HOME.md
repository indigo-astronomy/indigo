# INDIGO Documentation

## About INDIGO
- [Introduction to INDIGO](Introduction%20to%20INDIGO.pdf)
- [INDIGO vs INDI Comparison](INDI-COMPARISON.md)

## Getting Started
- [Installation](../README.md)
- [Building with Makefiles](MAKEFILES.md)
- [Server and Drivers Guide](INDIGO_SERVER_AND_DRIVERS_GUIDE.md)

## Core Concepts
- [Protocols (XML and JSON)](PROTOCOLS.md)
- [Properties](PROPERTIES.md)
- [Property Manipulation](PROPERTY_MANIPULATION.md)

## Driver & Client Development
- [Development Introduction](DEVELOPMENT.md)
- [Driver Development Basics](DRIVER_DEVELOPMENT_BASICS.md)
  > Every driver also has a README.md file in its own directory.
- [Timers and Handler Queues](TIMERS_AND_QUEUES.md)
- [Driver Code Generator Basics](DRIVER_GENERATOR_BASICS.md)
- [Driver Code Generator Migration](DRIVER_GENERATOR_MIGRATION.md)
- [Serial Device Simulators](SERIAL_DEVICE_SIMULATORS.md)
- [Driver Testing Basics](DRIVER_TESTING_BASICS.md)
- [Client Development Basics](CLIENT_DEVELOPMENT_BASICS.md)
- [Multi-instance Support](MULTI-INSTANCE_SUPPORT.md)
- [Device Access Control and Locking](INDIGO_DEVICE_ACCESS_CONTROL_AND_LOCKING.md)
- [RAW Image Format](INDIGO_RAW_IMAGE_FORMAT.md)
- [Native plate solver and index reference](../indigo_drivers/agent_platesolver/doc/PLATESOLVER.md)
- [Camera Driver Saved Images](CCD_DRIVER_SAVED_IMAGES.md)

## Agents
- [About Agents](INDIGO_AGENTS.md)
- [Imager Agent](../indigo_drivers/agent_imager/README.md)
- [Mount Agent](../indigo_drivers/agent_mount/README.md)
- [Guider Agent](../indigo_drivers/agent_guider/README.md)
- [Auxiliary Agent](../indigo_drivers/agent_auxiliary/README.md)
- [Native Platesolver Agent and technical reference](../indigo_drivers/agent_platesolver/doc/PLATESOLVER.md)
- [Astrometry Agent](../indigo_drivers/agent_astrometry/README.md)
- [ASTAP Agent](../obsoleted_drivers/agent_astap/README.md)
- [Config Agent](../indigo_drivers/agent_config/README.md)
- [Scheduler Agent](../indigo_drivers/agent_scheduler/README.md)
- [Script Agent](../indigo_drivers/agent_scripting/README.md)
- [Alpaca Agent](../indigo_drivers/agent_alpaca/README.md)
- [Snoop Agent](../obsoleted_drivers/agent_snoop/README.md)

## Scripting
- [INDIGO Scripting Guide](INDIGO_SCRIPT_GUIDE.md)
- [Scripting Basics](SCRIPTING_BASICS.md)
- [Script based Sequencer](../indigo_drivers/agent_scripting/library/Sequencer.md)

## User Guides
Imaging, guiding and alignment guides for using INDIGO.
- [Imager Autofocus Tuning](IMAGING_AF_TUNING.md)
- [Imager Multi-camera Synchronization](INDIGO_IMAGER_MULTICAMERA_SYNCHRONIZATION.md)
- [Polar Alignment](POLAR_ALIGNMENT.md)
- [Plate Solving](PLATE_SOLVING.md)
- [Scheduler User Guide](INDIGO_SCHEDULER_GUIDE.md)
- [Scheduler Task Rules Cheatsheet](SCHEDULER_TASK_RULES_CHEATSHEET.md)
- [Downloading Saved Files with indigo_files](INDIGO_FILES_GUIDE.md)
- [Guider Detection Modes](INDIGO_GUIDER_DETECTION_MODES.md)
- [Guider Correction Modes](INDIGO_GUIDER_CORRECTION_MODES.md)
- [AO Guiding: Mount Only, AO Only, and Combined](AO_GUIDING.md)
- [Guider Dithering](INDIGO_GUIDER_DITHERING.md)
- [Guiding PI Controller Tuning](GUIDING_PI_CONTROLLER_TUNING.md)
- [Guiding Correction Response Tuning](GUIDING_CORRECTION_RESPONSE_TUNING.md)
- [Guiding Misconceptions](GUIDING_MISCONCEPTIONS.md)

## Project
- [Change Log](../CHANGELOG.md)
- [Todos](../TODO.md)
- [Authors](../AUTHORS.md)
- [License](../LICENSE.md)
