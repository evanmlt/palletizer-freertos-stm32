#include "stm32f0xx.h"
#include "main.h"
#include "bsp.h"
#include <string.h>

#define	FRAME_LENGTH		14
#define FRAME_LENGTH_ACT	7
#define FRAME_LENGTH_SENS	7

#define	TAG_SENSORS			0xA8
#define	TAG_ACTUATORS		0xAD
#define TAG_UPDATE			0xA3

// Static functions
static void SystemClock_Config(void);

uint32_t free_heap_size;                  // <- Variable globale


typedef uint32_t sensors_t;
typedef uint32_t actuators_t;

// Structure pour les messages de subscription
typedef struct
{
    TaskHandle_t task_handle;
    uint32_t sensor_mask;   // Masque des capteurs à surveiller
    uint32_t sensor_value;  // Valeur attendue (avec masque)
} subscribe_message_t;

// Structure pour publier les actuateurs
typedef struct
{
    uint8_t mef_id;
    actuators_t actuators;
} actuator_message_t;

#define SUBSCRIBE_TABLE_SIZE 10

// Queues et synchronisation
xQueueHandle xQueueSubscribe;          // Pour les subscriptions
xQueueHandle xQueueActuatorPublish;    // Pour publier les actuateurs

xSemaphoreHandle xSem_DMA_TC;
xSemaphoreHandle xUartMutex;

TaskHandle_t xTaskMEF_Handle[6];

uint8_t	rx_dma_buffer[FRAME_LENGTH];
uint8_t tx_dma_buffer[256];

// Table de subscriptions
subscribe_message_t subscription_table[SUBSCRIBE_TABLE_SIZE];
sensors_t current_sensors = 0;

// FreeRTOS tasks
void vTaskWrite(void *pvParameters);
void vTaskPublish(void *pvParameters);

void vTaskMEF_DistribCarton(void *pv);
void vTaskMEF_BlocageEntree(void *pv);
void vTaskMEF_Poussoir(void *pv);
void vTaskMEF_DistribPalette(void *pv);
void vTaskMEF_Porte(void *pv);
void vTaskMEF_Ascenseur(void *pv);


// Main function
int main()
{
    // Configure System Clock
    //SystemClock_Config();

    // Initialize LED & Button pin
    BSP_LED_Init();
    BSP_PB_Init();

    // Initialize Debug Console
    BSP_Console_Init();

    // Start Trace Recording
    xTraceEnable(TRC_START);

    // Create Queues
    xQueueSubscribe = xQueueCreate(10, sizeof(subscribe_message_t));
    xQueueActuatorPublish = xQueueCreate(6, sizeof(actuator_message_t));

    xSem_DMA_TC = xSemaphoreCreateBinary();
    xUartMutex = xSemaphoreCreateMutex();
    xSemaphoreTake(xSem_DMA_TC, 0);

    // Initialize subscription table
    memset(subscription_table, 0, sizeof(subscription_table));

    /* Tasks system */
    xTaskCreate(vTaskWrite,   "Write",   96, NULL, 2, NULL);
    xTaskCreate(vTaskPublish, "Publish", 96, NULL, 1, NULL);

    /* MEF tasks */
    xTaskCreate(vTaskMEF_DistribCarton,  "MEF_Carton",   80, NULL, 3, &xTaskMEF_Handle[0]);
    xTaskCreate(vTaskMEF_BlocageEntree,  "MEF_Blocage",  80, NULL, 4, &xTaskMEF_Handle[1]);
    xTaskCreate(vTaskMEF_Poussoir,       "MEF_Poussoir", 80, NULL, 4, &xTaskMEF_Handle[2]);
    xTaskCreate(vTaskMEF_DistribPalette, "MEF_Palette",  80, NULL, 6, &xTaskMEF_Handle[3]);
    xTaskCreate(vTaskMEF_Porte,          "MEF_Porte",    80, NULL, 5, &xTaskMEF_Handle[4]);
    xTaskCreate(vTaskMEF_Ascenseur,      "MEF_Asc",      80, NULL, 5, &xTaskMEF_Handle[5]);

	free_heap_size = xPortGetFreeHeapSize();  // <- A glisser dans n'importe quelle tâche periodique

    // Start the Scheduler
    vTaskStartScheduler();

    while(1)
    {
        // The program should never be here...
    }
}

/*
 * Clock configuration for the Nucleo STM32F072RB board
 * HSE input Bypass Mode            -> 8MHz
 * SYSCLK, AHB, APB1                -> 48MHz
 * PA8 as MCO with /16 prescaler    -> 3MHz
 */
static void SystemClock_Config()
{
    uint32_t	HSE_Status;
    uint32_t	PLL_Status;
    uint32_t	SW_Status;
    uint32_t	timeout = 0;
    timeout = 1000000;

    // Start HSE in Bypass Mode
    RCC->CR |= RCC_CR_HSEBYP;
    RCC->CR |= RCC_CR_HSEON;

    // Wait until HSE is ready
    do
    {
        HSE_Status = RCC->CR & RCC_CR_HSERDY_Msk;
        timeout--;
    } while ((HSE_Status == 0) && (timeout > 0));

    // Select HSE as PLL input source
    RCC->CFGR &= ~RCC_CFGR_PLLSRC_Msk;
    RCC->CFGR |= (0x02 <<RCC_CFGR_PLLSRC_Pos);

    // Set PLL PREDIV to /1
    RCC->CFGR2 = 0x00000000;

    // Set PLL MUL to x6
    RCC->CFGR &= ~RCC_CFGR_PLLMUL_Msk;
    RCC->CFGR |= (0x04 <<RCC_CFGR_PLLMUL_Pos);

    // Enable the main PLL
    RCC-> CR |= RCC_CR_PLLON;
    // Wait until PLL is ready
    do
    {
        PLL_Status = RCC->CR & RCC_CR_PLLRDY_Msk;
        timeout--;
    } while ((PLL_Status == 0) && (timeout > 0));

    // Set AHB prescaler to /4
    RCC->CFGR &= ~RCC_CFGR_HPRE_Msk;
    RCC->CFGR |= RCC_CFGR_HPRE_DIV4; //pour 12MHz

    //Set APB1 prescaler to /1
    RCC->CFGR &= ~RCC_CFGR_PPRE_Msk;
    RCC->CFGR |= RCC_CFGR_PPRE_DIV1;

    // Enable FLASH Prefetch Buffer and set Flash Latency
    FLASH->ACR = FLASH_ACR_PRFTBE; //| FLASH_ACR_LATENCY;

    // Select the main PLL as system clock source
    RCC->CFGR &= ~RCC_CFGR_SW;
    RCC->CFGR |= RCC_CFGR_SW_PLL;

    // Wait until PLL becomes main switch input
    do
    {
        SW_Status = (RCC->CFGR & RCC_CFGR_SWS_Msk);
        timeout--;
    } while ((SW_Status != RCC_CFGR_SWS_PLL) && (timeout > 0));

    // Update SystemCoreClock global variable
    SystemCoreClockUpdate();
}


// Task Publish
void vTaskPublish(void *pvParameters)
{
    subscribe_message_t sub_msg;
    portTickType xLastWakeTime;

    xLastWakeTime = xTaskGetTickCount();

    while (1)
    {

        //Lire les capteurs directement depuis le buffer DMA
        current_sensors = 0;
		current_sensors |= rx_dma_buffer[1];
		current_sensors |= (rx_dma_buffer[2] << 8U);
		current_sensors |= (rx_dma_buffer[3] << 16U);
		current_sensors |= (rx_dma_buffer[4] << 24U);


        //Vérifier s'il y a de nouvelles subscriptions
        if (xQueueReceive(xQueueSubscribe, &sub_msg, 0))
        {
        	//my_printf("\r\nSubscribing: Task=0x%08lx Mask=0x%08lx Value=0x%08lx\r\n",
        	  //                    (uint32_t)sub_msg.task_handle, sub_msg.sensor_mask, sub_msg.sensor_value);


        	//BSP_LED_On();
        	// Vérifier si la subscription existe déjà
            int existe = 0;
            for (int i = 0; i < SUBSCRIBE_TABLE_SIZE; i++)
            {
                if (subscription_table[i].task_handle == sub_msg.task_handle &&
                	subscription_table[i].sensor_mask == sub_msg.sensor_mask &&
                    subscription_table[i].sensor_value == sub_msg.sensor_value)
                {
                    existe = 1;
                    break;
                }
            }

            if (!existe)
            {
                // Trouver un slot libre
                int free_index = -1;
                for (int j = 0; j < SUBSCRIBE_TABLE_SIZE; j++)
                {
                    if (subscription_table[j].task_handle == 0)
                    {
                        free_index = j;
                        break;
                    }
                }

                if (free_index == -1)
                {
                    //my_printf("Erreur: Table de subscription pleine!\r\n");
                }
                else
                {
                    //my_printf("Adding subscription in slot [%d]\r\n", free_index);
                    subscription_table[free_index] = sub_msg;

                    // Afficher la table
//                    for (int i = 0; i < SUBSCRIBE_TABLE_SIZE; i++)
//                    {
//                        if (subscription_table[i].task_handle != NULL)
//                        {
////                            my_printf("[%d] SemID=%d Mask=0x%08lx Value=0x%08lx\r\n",
////                                      i,
////									  (uint32_t)subscription_table[i].task_handle,
////                                      subscription_table[i].sensor_mask,
////                                      subscription_table[i].sensor_value);
//                        }
//                    }
                }
            }
            else
            {
                //my_printf("Subscription already exists\r\n");
            }
        }

        //Vérifier les subscriptions et débloquer les notifs
        for (int i = 0; i < SUBSCRIBE_TABLE_SIZE; i++)
        {
            if (subscription_table[i].task_handle != NULL)
            {
                // Appliquer le masque et comparer
                uint32_t masked_sensors = current_sensors & subscription_table[i].sensor_mask;

                if (masked_sensors == subscription_table[i].sensor_value)
                {
                    TaskHandle_t task_handle = subscription_table[i].task_handle;

                	//BSP_LED_Off();

                    //my_printf("test %d", subscription_table[i].sensor_value);

                    // Envoyer la notification
                    xTaskNotify(task_handle, 0x01, eSetBits);
                    //my_printf("Delete subscription at slot [%d]\r\n", i);

                    // Supprimer la subscription
                    subscription_table[i].task_handle = NULL;
                    subscription_table[i].sensor_mask = 0;
                    subscription_table[i].sensor_value = 0;
                }
            }
        }

        vTaskDelayUntil(&xLastWakeTime, pdMS_TO_TICKS(50));
    }
}


// Task Write - Collecte les actuators et envoie via UART
void vTaskWrite(void *pvParameters)
{
    // Set priority level 6 for DMA1_Channel4 interrupts
    NVIC_SetPriority(DMA1_Channel4_5_6_7_IRQn, 6);
    // Enable DMA1_Channel4 interrupts
    NVIC_EnableIRQ(DMA1_Channel4_5_6_7_IRQn);

    actuator_message_t act_msg;
    actuators_t actuators_mef[6];
    actuators_t actuators_final = 0;
    uint8_t buffer[7];

    // Tapis toujours actifs (base permanente)
    const actuators_t tapis_base = Tapis_Carton_Vers_Palettiseur |
                                    Tapis_Distribution_Cartons |
                                    Tapis_Distribution_Palettes |
                                    Tapis_Fin |
                                    Tapis_Palette_Vers_Ascenceur |
									Charger_Palettiseur |
									Remover;

    // Initialiser à 0
    for (int i = 0; i < 6; i++)
        actuators_mef[i] = 0;

    while (1)
    {
        // Lire tous les messages d'actuateurs disponibles
        while (xQueueReceive(xQueueActuatorPublish, &act_msg, 0) == pdTRUE)
        {
            if (act_msg.mef_id < 6)
            {
                actuators_mef[act_msg.mef_id] = act_msg.actuators;
//                my_printf("MEF[%d] actuators = 0x%08lx\r\n",
//                          act_msg.mef_id, act_msg.actuators);
            }
        }

        //Fusionner : tapis de base + OR de toutes les MEF
        actuators_final = tapis_base;
        for (int i = 0; i < 6; i++)
        {
            actuators_final |= actuators_mef[i];
        }

        // Préparer la trame
        buffer[0] = 0xAD;
        buffer[1] = (uint8_t)(actuators_final & 0xFF);
        buffer[2] = (uint8_t)((actuators_final >> 8) & 0xFF);
        buffer[3] = (uint8_t)((actuators_final >> 16) & 0xFF);
        buffer[4] = (uint8_t)((actuators_final >> 24) & 0xFF);
        buffer[5] = 0x00;
        buffer[6] = '\n';

        // Copier dans le buffer DMA
        for (int i = 0; i < 7; i++)
            tx_dma_buffer[i] = buffer[i];

        xSemaphoreTake(xUartMutex, portMAX_DELAY);

        DMA1_Channel4->CCR &= ~DMA_CCR_EN;
        DMA1_Channel4->CMAR  = (uint32_t)tx_dma_buffer;
        DMA1_Channel4->CNDTR = 7;

        // Nettoyage flags
        DMA1->IFCR = DMA_IFCR_CTCIF4 | DMA_IFCR_CGIF4;

        USART2->CR3 |= USART_CR3_DMAT;
        DMA1_Channel4->CCR |= DMA_CCR_EN;

        // attendre fin TX DMA
        xSemaphoreTake(xSem_DMA_TC, portMAX_DELAY);

        // Stop DMA
        DMA1_Channel4->CCR &= ~DMA_CCR_EN;
        USART2->CR3 &= ~USART_CR3_DMAT;

        xSemaphoreGive(xUartMutex);

        vTaskDelay(pdMS_TO_TICKS(100));
    }
}


// MEF Distrib Carton
void vTaskMEF_DistribCarton(void *pv)
{
    subscribe_message_t sub_msg;
    actuator_message_t act_msg;
    uint32_t notification;

    TaskHandle_t my_handle = xTaskGetCurrentTaskHandle();

    int compteur = 0;


    while (1)
    {
        compteur = 0;

        while (compteur < 2)
        {
            // Activer distribution
            act_msg.mef_id = 0;
            act_msg.actuators = Distribution_Cartons;
            xQueueSendToBack(xQueueActuatorPublish, &act_msg, 0);

            //attendre que le carton soit envoyé (sensor carton envoye passe à 1 puis 0)
            sub_msg.task_handle = my_handle;
            sub_msg.sensor_mask = Carton_Envoye;
			sub_msg.sensor_value = Carton_Envoye;

			xQueueSendToBack(xQueueSubscribe, &sub_msg, 0);

			xTaskNotifyWait(0x00, 0xFFFFFFFF, &notification, portMAX_DELAY);


            sub_msg.task_handle = my_handle;
            sub_msg.sensor_mask = Carton_Envoye;
            sub_msg.sensor_value = 0;

            xQueueSendToBack(xQueueSubscribe, &sub_msg, 0);

            xTaskNotifyWait(0x00, 0xFFFFFFFF, &notification, portMAX_DELAY);

        	//1 carton validé et envoyé
            compteur++;

        }


        // Désactiver distribution car 2 cartons passés
        act_msg.mef_id = 0;
        act_msg.actuators = 0;
        xQueueSendToBack(xQueueActuatorPublish, &act_msg, 0);


        // Attente avant prochain cycle
		xTaskNotifyGive(xTaskMEF_Handle[1]); //notifier le bloqueur

		ulTaskNotifyTake(pdTRUE, portMAX_DELAY);

    }
}

void vTaskMEF_BlocageEntree(void *pv)
{
    subscribe_message_t sub_msg;
    actuator_message_t act_msg;
    uint32_t notification;

    TaskHandle_t my_handle = xTaskGetCurrentTaskHandle();


    while (1)
    {
	    act_msg.mef_id = 1;
		act_msg.actuators = Blocage_Entree_Palettiseur;
		xQueueSendToBack(xQueueActuatorPublish, &act_msg, 0);

		ulTaskNotifyTake(pdTRUE, portMAX_DELAY); //attend la notif de la tache d'avant (2cartons envoyés)


        //Attendre présence 1er carton à l’entrée
        sub_msg.task_handle = my_handle;
        sub_msg.sensor_mask = Entree_Palettiseur;
        sub_msg.sensor_value = 0;
        xQueueSendToBack(xQueueSubscribe, &sub_msg, 0);
        xTaskNotifyWait(0x00, 0xFFFFFFFF, &notification, portMAX_DELAY);

		//Attendre les deux cartons
		sub_msg.task_handle = my_handle;
		sub_msg.sensor_mask = Entree_Palettiseur;
		sub_msg.sensor_value = Entree_Palettiseur;
		xQueueSendToBack(xQueueSubscribe, &sub_msg, 0);
		xTaskNotifyWait(0x00, 0xFFFFFFFF, &notification, portMAX_DELAY);

		sub_msg.task_handle = my_handle;
		sub_msg.sensor_mask = Entree_Palettiseur;
		sub_msg.sensor_value = 0;
		xQueueSendToBack(xQueueSubscribe, &sub_msg, 0);
		xTaskNotifyWait(0x00, 0xFFFFFFFF, &notification, portMAX_DELAY);

        //laisser passer les cartons
		act_msg.actuators = 0;
		xQueueSendToBack(xQueueActuatorPublish, &act_msg, 0);


		//Attendre entrée vide (cartons passés)
		sub_msg.task_handle = my_handle;
		sub_msg.sensor_mask = Butee_Carton;
		sub_msg.sensor_value = Butee_Carton;
		xQueueSendToBack(xQueueSubscribe, &sub_msg, 0);
		xTaskNotifyWait(0x00, 0xFFFFFFFF, &notification, portMAX_DELAY);

		 //Refermer le blocage
		//act_msg.actuators = 0;
		//xQueueSendToBack(xQueueActuatorPublish, &act_msg, 0);
		xTaskNotifyGive(xTaskMEF_Handle[0]); //redistribuer des cartons
		xTaskNotifyGive(xTaskMEF_Handle[2]); // notifie le poussoir


    }
}



void vTaskMEF_Poussoir(void *pv)
{
    subscribe_message_t sub_msg;
    actuator_message_t act_msg;
    uint32_t notification;

    TaskHandle_t my_handle = xTaskGetCurrentTaskHandle();

    uint8_t compteur = 0; //ce ui va permettre d'avertir la porte seulement au bon mometn

    while (1)
    {
		ulTaskNotifyTake(pdTRUE, portMAX_DELAY); //attend la notif de la tache d'avant

        //Attendre butee carton
        sub_msg.task_handle = my_handle;
        sub_msg.sensor_mask = Butee_Carton;
        sub_msg.sensor_value = Butee_Carton;
        xQueueSendToBack(xQueueSubscribe, &sub_msg, 0);
        xTaskNotifyWait(0x00, 0xFFFFFFFF, &notification, portMAX_DELAY);

        //pousser les cartons
	    act_msg.mef_id = 2;
		act_msg.actuators = Poussoir;
		xQueueSendToBack(xQueueActuatorPublish, &act_msg, 0);

		//Attendre limite poussoir (0 puis 1)
		sub_msg.task_handle = my_handle;
		sub_msg.sensor_mask = Limite_Poussoir;
		sub_msg.sensor_value = 0;
		xQueueSendToBack(xQueueSubscribe, &sub_msg, 0);
		xTaskNotifyWait(0x00, 0xFFFFFFFF, &notification, portMAX_DELAY);

		sub_msg.task_handle = my_handle;
		sub_msg.sensor_mask = Limite_Poussoir;
		sub_msg.sensor_value = Limite_Poussoir;
		xQueueSendToBack(xQueueSubscribe, &sub_msg, 0);
		xTaskNotifyWait(0x00, 0xFFFFFFFF, &notification, portMAX_DELAY);

        //arreter de pousser les cartons
		act_msg.actuators = 0;
		xQueueSendToBack(xQueueActuatorPublish, &act_msg, 0);

		compteur ++;
		if (compteur ==3)
		{
			xTaskNotifyGive(xTaskMEF_Handle[4]); // notifie la porte lorsqu'il a poussé 3x
			compteur = 0;
		}

    }
}



void vTaskMEF_DistribPalette(void *pv)
{
    actuator_message_t act_msg;



    while (1)
    {
		ulTaskNotifyTake(pdTRUE, portMAX_DELAY); //attend la notif d'ascenseur

        //distrib palette
	    act_msg.mef_id = 3;
		act_msg.actuators = Distribution_Palette;
		xQueueSendToBack(xQueueActuatorPublish, &act_msg, 0);

		//Delai car aucun capteur
		vTaskDelay(pdMS_TO_TICKS(200));


        //arreter distrib palette
	    act_msg.mef_id = 3;
		act_msg.actuators = 0;
		xQueueSendToBack(xQueueActuatorPublish, &act_msg, 0);

		xTaskNotifyGive(xTaskMEF_Handle[5]); // notifie l'ascensceur


    }
}


void vTaskMEF_Porte(void *pv)
{
    subscribe_message_t sub_msg;
    actuator_message_t act_msg;
    uint32_t notification;

    TaskHandle_t my_handle = xTaskGetCurrentTaskHandle();

    while (1)
    {
		ulTaskNotifyTake(pdTRUE, portMAX_DELAY); //attend la notif de la tache d'avant

        //clamper un max
	    act_msg.mef_id = 4;
		act_msg.actuators = Clamp;
		xQueueSendToBack(xQueueActuatorPublish, &act_msg, 0);

		//une fois clampé on ouvre la porte
        sub_msg.task_handle = my_handle;
        sub_msg.sensor_mask = Clamped;
        sub_msg.sensor_value = Clamped;
        xQueueSendToBack(xQueueSubscribe, &sub_msg, 0);
        xTaskNotifyWait(0x00, 0xFFFFFFFF, &notification, portMAX_DELAY);

        //ouvrir la porte
		act_msg.actuators = Porte |Clamp;
		xQueueSendToBack(xQueueActuatorPublish, &act_msg, 0);

		//Attendre porte ouverte à fond
		sub_msg.task_handle = my_handle;
		sub_msg.sensor_mask = Limite_Porte;
		sub_msg.sensor_value = 0;
		xQueueSendToBack(xQueueSubscribe, &sub_msg, 0);
		xTaskNotifyWait(0x00, 0xFFFFFFFF, &notification, portMAX_DELAY);

		sub_msg.task_handle = my_handle;
		sub_msg.sensor_mask = Limite_Porte;
		sub_msg.sensor_value = Limite_Porte;
		xQueueSendToBack(xQueueSubscribe, &sub_msg, 0);
		xTaskNotifyWait(0x00, 0xFFFFFFFF, &notification, portMAX_DELAY);

		xTaskNotifyGive(xTaskMEF_Handle[5]); // notifie l'ascensceur

		ulTaskNotifyTake(pdTRUE, portMAX_DELAY); //attend la notif de ascenseur descendu

        //fermer la porte
		act_msg.actuators = 0;
		xQueueSendToBack(xQueueActuatorPublish, &act_msg, 0);

		//attendre que la porte soit fermée pour notifier
		sub_msg.task_handle = my_handle;
		sub_msg.sensor_mask = Limite_Poussoir;
		sub_msg.sensor_value = 0;
		xQueueSendToBack(xQueueSubscribe, &sub_msg, 0);
		xTaskNotifyWait(0x00, 0xFFFFFFFF, &notification, portMAX_DELAY);

		sub_msg.task_handle = my_handle;
		sub_msg.sensor_mask = Limite_Porte;
		sub_msg.sensor_value = Limite_Porte;
		xQueueSendToBack(xQueueSubscribe, &sub_msg, 0);
		xTaskNotifyWait(0x00, 0xFFFFFFFF, &notification, portMAX_DELAY);

		//xTaskNotifyGive(xTaskMEF_Handle[5]); // notifie l'ascensceur


    }
}


void vTaskMEF_Ascenseur(void *pv)
{
    subscribe_message_t sub_msg;
    actuator_message_t act_msg;
    uint32_t notification;

    TaskHandle_t my_handle = xTaskGetCurrentTaskHandle();

    while (1)
    {
		xTaskNotifyGive(xTaskMEF_Handle[3]); // notifie qu'une palette peut partir



		ulTaskNotifyTake(pdTRUE, portMAX_DELAY); //attend la notif de distrib palette

        //charger la palette sur l'ascenseur
	    act_msg.mef_id = 5;
		act_msg.actuators = Charger_Palette;
		xQueueSendToBack(xQueueActuatorPublish, &act_msg, 0);

		//attendre que la palette soit là
        sub_msg.task_handle = my_handle;
        sub_msg.sensor_mask = Sortie_Palette;
        sub_msg.sensor_value = Sortie_Palette;
        xQueueSendToBack(xQueueSubscribe, &sub_msg, 0);
        xTaskNotifyWait(0x00, 0xFFFFFFFF, &notification, portMAX_DELAY);

        //arreter charger la palette sur l'ascenseur, le monter à l'étage 1
		act_msg.actuators = Ascenceur_To_Limit | Monter_Ascenceur;
		xQueueSendToBack(xQueueActuatorPublish, &act_msg, 0);

        sub_msg.task_handle = my_handle;
        sub_msg.sensor_mask = Ascenceur_Etage_1;
        sub_msg.sensor_value = Ascenceur_Etage_1;
        xQueueSendToBack(xQueueSubscribe, &sub_msg, 0);
        xTaskNotifyWait(0x00, 0xFFFFFFFF, &notification, portMAX_DELAY);

        //arreter charger la palette sur l'ascenseur, le monter à l'étage 1
		act_msg.actuators = 0;
		xQueueSendToBack(xQueueActuatorPublish, &act_msg, 0);

		ulTaskNotifyTake(pdTRUE, portMAX_DELAY); //attend la notif de porte

        //descendre à l'étage 2
		act_msg.actuators = Descendre_Ascenceur;
		xQueueSendToBack(xQueueActuatorPublish, &act_msg, 0);

        sub_msg.task_handle = my_handle;
        sub_msg.sensor_mask = Ascenceur_Etage_1;
        sub_msg.sensor_value = 0;
        xQueueSendToBack(xQueueSubscribe, &sub_msg, 0);
        xTaskNotifyWait(0x00, 0xFFFFFFFF, &notification, portMAX_DELAY);

		//act_msg.actuators = 0;
		//xQueueSendToBack(xQueueActuatorPublish, &act_msg, 0);

		xTaskNotifyGive(xTaskMEF_Handle[4]); // notifie la porte qu'elle peut se refermer

		ulTaskNotifyTake(pdTRUE, portMAX_DELAY); //attend la 2e notif de porte

		//descendre tout en bas
		act_msg.actuators = Descendre_Ascenceur | Ascenceur_To_Limit;
		xQueueSendToBack(xQueueActuatorPublish, &act_msg, 0);

        sub_msg.task_handle = my_handle;
        sub_msg.sensor_mask = Ascenceur_Etage_RDC;
        sub_msg.sensor_value = Ascenceur_Etage_RDC;
        xQueueSendToBack(xQueueSubscribe, &sub_msg, 0);
        xTaskNotifyWait(0x00, 0xFFFFFFFF, &notification, portMAX_DELAY);

		xTaskNotifyGive(xTaskMEF_Handle[4]); // notifie la porte qu'elle peut se refermer

		//ca part enfin
		act_msg.actuators = Charger_Palette;
		xQueueSendToBack(xQueueActuatorPublish, &act_msg, 0);

		//Attendre palette partie
		sub_msg.task_handle = my_handle;
		sub_msg.sensor_mask = Sortie_Palette;
		sub_msg.sensor_value = 0;
		xQueueSendToBack(xQueueSubscribe, &sub_msg, 0);
		xTaskNotifyWait(0x00, 0xFFFFFFFF, &notification, portMAX_DELAY);

		act_msg.actuators = 0;
		xQueueSendToBack(xQueueActuatorPublish, &act_msg, 0);

    }
}


void vApplicationIdleHook(void)
{
    __WFI();
}
