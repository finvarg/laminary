# Laminary RX

KiCad 10 board layout for the FPGA receiver designed to connect to Ian Canada's FifoPi. Open `Laminary-RX-RevA.kicad_pro` in KiCad. The local footprint library and project-specific 3D models are included. Standard 3D models are loaded from KiCad's installed model libraries.

JP1 selects the PHY supply. Pins 1–2 select the board's 3.3 V rail. Pins 2–3 select regulated external 3.3 V on J5. Change the jumper with both supplies off. External-supply startup and back-powering through signal pins still require bench verification.
