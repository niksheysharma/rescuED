RescuED — Adaptive Emergency Response & Dispatch System
   
RescuED is an advanced full-stack emergency dispatch and routing management platform. It bridges high-performance data structures and algorithms in C++ with a dynamic, real-time web dashboard via an SQLite database and PHP backend.
Designed for optimal emergency response, the system handles real-time patient triage, dynamic road closures, and multi-ambulance fleet tracking entirely through an intuitive web interface.
________________


🏗️ System Architecture
RescuED operates on a decoupled, real-time synchronization architecture:
┌────────────────────────┐      PRAGMA polling      ┌──────────────────────┐
│  HTML/JS Dashboard     │ ◄─────────────────────── │ SQLite Database      │
│  (Browser Client)      │ ───────────────►         │ (rescued.db)         │
└────────────────────────┘      HTTP POST/GET       └──────────────────────┘
            │                                                    ▲
            └────────────────────── api.php ─────────────────────┘
                                       ▲
                                       │ Database Sync
                                       ▼
                       ┌──────────────────────────────┐
                       │ C++ Backend Engine           │
                       │ (A*, Bellman-Ford, Max-Heap) │
                       └──────────────────────────────┘
1. Core Pathfinding Engine (C++): Manages graph representations (Adjacency List), priority queues (Max-Heap for patient triage), and shortest-path routing algorithms ( and Bellman-Ford).
2. Database Layer (SQLite): Persists map nodes, roads, roadblock states, incoming patient calls, ambulance fleets, and route history logs (rescued.db).
3. Backend API (PHP): Acts as a lightweight bridge connecting browser commands with the SQLite database.
4. Interactive Dashboard (HTML / CSS / JavaScript): Provides a visual node-link map canvas, live telemetry panels, fleet management controls, and real-time polling updates.
________________


✨ Key Features
   * Max-Heap Patient Triage: Automatically prioritizes incoming emergency calls based on severity scores.
   * Multi-Ambulance Fleet Management: Tracks multiple units (EMS-101 through EMS-105), manages their statuses (idle, dispatched), and supports manual unit resetting directly from the browser.
   * Advanced Pathfinding ( & Bellman-Ford): Calculates primary and alternative optimal routes from incident locations to hospitals.
   * Dynamic Road Blocking & Adaptive Rerouting: Allows operators to block roads or introduce travel delays on the fly, triggering mid-route adaptive rerouting.
   * Persistent Route History: Automatically logs primary, alternative, and adaptive routes into the database for auditing and presentation review.
________________


📂 Project Structure
DS_project/
├── main.cpp          # C++ core engine (A*, Bellman-Ford, Priority Queue)
├── api.php           # PHP backend API bridge
├── index.html        # Interactive web dashboard frontend
├── schema.sql        # Database schema and seed data initialization
├── rescued.db        # SQLite database file (auto-generated)
└── rescued.exe       # Compiled C++ executable binary

________________
🚀 Getting Started & Installation
Prerequisites
Make sure you have the following installed on your machine:
      * GCC / G++ Compiler (supporting C++17)
      * SQLite3 development libraries
      * PHP (8.x or higher)
1. Clone the Repository
git clone https://github.com/niksheysharma/rescuED.git
cd rescuED
2. Initialize the Database
Build the database schema using the C++ binary with the initialization flag:
.\rescued.exe --init
3. Compile the C++ Engine (If modified)
g++ -std=c++17 main.cpp -lsqlite3 -o rescued.exe

________________
🏃 Running the Application
      1. Start the PHP Development Server:
php -S localhost:8000
      2. Launch the C++ Engine (Background Runner):
.\rescued.exe
      3. Open the Dashboard: Open your browser and navigate to: 👉 http://localhost:8000/index.html
________________


🎮 Presentation Controls
      * Dispatch Call: Click the dispatch button on the web dashboard to assign the highest-priority patient to an available idle ambulance.
      * Block / Unblock Roads: Click any road hazard pill on the visual map to toggle road blocks instantly.
      * Free Unit: Use the fleet panel to reset an ambulance's status back to idle once a mission is complete.
