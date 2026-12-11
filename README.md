# Real-time control of an automated palletizer (FreeRTOS, STM32)

[English](#english) | [Français](#français)

![Palletizer simulated in Factory I/O](docs/images/factoryio_scene.png)

## English

School project, December 2025 to February 2026 (4th year of engineering school, MEA).

Multitask real-time controller for an automated palletizer simulated in Factory I/O. The controller runs FreeRTOS on an STM32F072 (Cortex-M0) and talks to the simulation over UART. The project is a full redesign of a previous single-task sequential controller, followed by CPU, RAM and power optimisation analysed with Percepio Tracealyzer.

### Architecture

![Software architecture](docs/images/architecture.png)

- **Publish task**: receives the sensor frame over UART with DMA, rebuilds a 32-bit word of sensor states and implements a publish/subscribe mechanism. Control tasks subscribe to a sensor mask and an expected value, and are notified when the condition is met.
- **Write task**: collects actuator commands sent by the control tasks through a message queue, builds the UART frame and sends it with DMA. Access to the UART is protected by a mutex.
- **Six state-machine tasks**: carton feeding, entry blocking (cartons by pairs), pusher, pallet feeding, door and elevator. Transitions are triggered only by sensor events or by notifications from other tasks, so there is no busy waiting.

Tasks communicate through direct-to-task notifications and message queues. Priorities follow the role of each task: Publish highest, then Write, then the state machines according to how often they are used in a cycle.

### Results

- The full palletizing cycle runs without deadlock and pallets follow one another correctly.
- Tracealyzer shows that the CPU is idle more than 99% of the time; most of the remaining load is in Publish and Write, which is consistent with their central role.
- **Power**: from about 14.5 mA to under 3 mA, by lowering the CPU clock (48 MHz down to 8 MHz, with the UART baud rate adapted), entering sleep mode with `__WFI()` in the idle hook, and slowing down the tick.
- **RAM**: stack sizes tuned per task from the Tracealyzer unused-stack view (80 words for state machines, 96 for Publish and Write, with a safety margin), FreeRTOS heap reduced to 6 KB. RAM usage went from 95% to about 54% without trace streaming.

| Communication flow | CPU usage per task |
|---|---|
| ![Communication flow](docs/images/communication_flow.png) | ![CPU usage](docs/images/cpu_usage.png) |

The full report (in French) is in [docs/rapport-projet.pdf](docs/rapport-projet.pdf).

### Repository layout

| Path | Content |
|---|---|
| `app/` | Application: tasks, state machines, FreeRTOS configuration |
| `bsp/` | Board support (LED, push button, console UART) |
| `cmsis/` | CMSIS and STM32F0 device files |
| `FreeRTOS/` | FreeRTOS kernel |
| `TraceRecorder/` | Percepio trace recorder (J-Link RTT streaming) |
| `factoryio/` | Factory I/O scene used for the simulation |
| `STM32F072RBTx_FLASH.ld` | Linker script |

Tools: C, FreeRTOS, STM32F072 (Nucleo), STM32CubeIDE, Factory I/O, Tracealyzer.

---

## Français

Projet d'école, décembre 2025 à février 2026 (4e année d'école d'ingénieur, MEA).

Commande temps réel multitâche d'un palettiseur automatisé simulé sous Factory I/O. Le programme tourne sous FreeRTOS sur un STM32F072 (Cortex-M0) et communique avec la simulation par liaison série UART. Le projet reprend entièrement une première version mono-tâche séquentielle, puis optimise le CPU, la RAM et la consommation à l'aide de Tracealyzer.

### Architecture

- **Tâche Publish** : reçoit la trame capteurs par UART avec DMA, reconstruit un mot de 32 bits et met en place un mécanisme publish/subscribe. Les tâches de contrôle s'abonnent à un masque de capteurs et à une valeur attendue, et sont notifiées quand la condition est remplie.
- **Tâche Write** : récupère les commandes d'actionneurs envoyées par les tâches de contrôle via une message queue, construit la trame UART et l'envoie par DMA. L'accès à l'UART est protégé par un mutex.
- **Six tâches machines à états** : distribution des cartons, blocage à l'entrée (cartons deux par deux), poussoir, distribution des palettes, porte et ascenseur. Les transitions sont déclenchées uniquement par des événements capteurs ou des notifications, sans attente active.

Les tâches communiquent par notifications et message queues. Les priorités suivent le rôle de chaque tâche : Publish en premier, puis Write, puis les machines à états selon leur sollicitation dans un cycle.

### Résultats

- Le cycle complet de palettisation s'exécute sans blocage.
- Tracealyzer montre que le CPU est inactif plus de 99 % du temps ; la charge restante est surtout dans Publish et Write.
- **Consommation** : de 14,5 mA environ à moins de 3 mA, en baissant la fréquence du CPU (de 48 MHz à 8 MHz, avec adaptation du baud rate), en utilisant le mode Sleep (`__WFI()` dans l'idle hook) et en ralentissant le tick.
- **RAM** : piles dimensionnées tâche par tâche à partir de la vue « unused stack » de Tracealyzer (80 mots pour les machines à états, 96 pour Publish et Write, avec une marge de sécurité), heap FreeRTOS réduit à 6 Ko. L'occupation RAM passe de 95 % à environ 54 % sans le streaming de trace.

Le rapport complet est disponible dans [docs/rapport-projet.pdf](docs/rapport-projet.pdf).

Outils : C, FreeRTOS, STM32F072 (Nucleo), STM32CubeIDE, Factory I/O, Tracealyzer.
