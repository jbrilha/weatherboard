use rumqttc::v5::{AsyncClient, EventLoop, MqttOptions, mqttbytes::QoS};
use std::{sync::Arc, time::Duration};
use tokio_util::bytes::Bytes;

use common::{MAX_PAYLOAD_LEN, Message, ToBoard, mqtt::Topic};
use tracing::{info, warn};

use crate::weather::service::WeatherService;

const PORT: u16 = 1883;
const MQTT_CLIENT_ID: &str = "weatherserver";

pub struct MqttService {
    client: AsyncClient,
    event_loop: EventLoop,
    weather: Arc<WeatherService>,
}

impl MqttService {
    pub fn new(client: AsyncClient, event_loop: EventLoop, weather: Arc<WeatherService>) -> Self {
        Self {
            client,
            event_loop,
            weather,
        }
    }

    pub fn default(weather: Arc<WeatherService>) -> Self {
        let host = std::env::var("MQTT_HOST").unwrap_or_else(|_| "localhost".into());
        let mqtt_opts = MqttOptions::new(MQTT_CLIENT_ID, host, PORT);

        let (client, event_loop) = AsyncClient::new(mqtt_opts, 10);
        MqttService::new(client, event_loop, weather)
    }

    pub async fn run(self) -> anyhow::Result<()> {
        let Self {
            client,
            mut event_loop,
            weather,
        } = self;
        tokio::spawn(async move {
            loop {
                if let Err(e) = event_loop.poll().await {
                    warn!("mqtt: {e}");
                    tokio::time::sleep(Duration::from_secs(1)).await;
                }
            }
        });

        let mut updates = weather.subscribe();
        updates.mark_changed();
        let mut buf = [0u8; MAX_PAYLOAD_LEN];
        loop {
            updates.changed().await?;
            let Some(payload) = weather.payload() else {
                continue;
            };
            let bytes = ToBoard::Weather(payload).encode(&mut buf)?;
            client
                .publish(
                    Topic::Weather.as_str(),
                    QoS::AtMostOnce,
                    true,
                    Bytes::copy_from_slice(bytes),
                )
                .await?;
            info!("published weather ({} bytes)", bytes.len());
        }
    }
}
