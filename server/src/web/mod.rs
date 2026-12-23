use std::sync::Arc;

use askama::Template;
use axum::{Json, Router, extract::State, http::StatusCode, response::Html, routing::get};
use tower_http::services::ServeDir;

use common::weather::{Condition, Day, WeatherPayload};
use enum_iterator::all;

use crate::weather::{self, Ip, service::WeatherService};

type WebResult<T> = Result<T, (StatusCode, String)>;

#[derive(Template)]
#[template(path = "index.html")]
struct IndexTemplate {
    p: WeatherPayload,
}

#[derive(Template)]
#[template(path = "weather.html")]
struct WeatherTemplate {
    p: WeatherPayload,
}

fn icon(condition: &Condition) -> &'static str {
    match condition {
        Condition::Sunny => "sun-light",
        Condition::PartlyCloudy => "cloud-sunny",
        Condition::Cloudy => "cloud",
        Condition::Fog => "fog",
        Condition::Rain => "rain",
        Condition::HeavyRain => "heavy-rain",
        Condition::Snow => "snow",
        Condition::Thunderstorm => "thunderstorm",
        Condition::Wind => "wind",
    }
}

fn hm(&(h, m): &(u8, u8)) -> String {
    format!("{h:02}:{m:02}")
}

fn forecast_day(today: &Day, i: &usize) -> &'static str {
    all::<Day>()
        .cycle()
        .nth(*today as usize + 1 + i)
        .unwrap()
        .as_short_str()
}

pub fn router() -> Router<Arc<WeatherService>> {
    let state_dir =
        std::env::var("STATE_DIRECTORY").unwrap_or_else(|_| env!("CARGO_MANIFEST_DIR").into());

    Router::new()
        .route("/", get(index))
        .nest_service("/firmware", ServeDir::new(format!("{state_dir}/firmware")))
        .route("/fragments/weather", get(weather_fragment))
        .route("/weather", get(weather_json))
        .nest_service(
            "/static",
            ServeDir::new(concat!(env!("CARGO_MANIFEST_DIR"), "/static")),
        )
}

fn render<T: Template>(template: T) -> WebResult<Html<String>> {
    template
        .render()
        .map(Html)
        .map_err(|err| (StatusCode::INTERNAL_SERVER_ERROR, err.to_string()))
}

fn bad_gateway(err: anyhow::Error) -> (StatusCode, String) {
    (StatusCode::BAD_GATEWAY, err.to_string())
}

fn payload(weather: &WeatherService) -> WebResult<WeatherPayload> {
    weather.payload().ok_or_else(|| {
        let reason = weather
            .last_error()
            .unwrap_or_else(|| "first fetch in progress".to_string());
        (
            StatusCode::SERVICE_UNAVAILABLE,
            format!("weather not available yet: {reason}"),
        )
    })
}

async fn index(State(weather): State<Arc<WeatherService>>) -> WebResult<Html<String>> {
    render(IndexTemplate {
        p: payload(&weather)?,
    })
}

async fn weather_fragment(State(weather): State<Arc<WeatherService>>) -> WebResult<Html<String>> {
    render(WeatherTemplate {
        p: payload(&weather)?,
    })
}

async fn weather_json() -> WebResult<Json<Ip>> {
    weather::weather_test().await.map(Json).map_err(bad_gateway)
}
