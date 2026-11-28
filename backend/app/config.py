"""Settings loaded from environment / backend/.env. Secrets live only here, never on the device."""
from typing import Literal

from pydantic_settings import BaseSettings, SettingsConfigDict


class Settings(BaseSettings):
    model_config = SettingsConfigDict(env_file=".env", extra="ignore")

    parc_mode: Literal["mock", "agora"] = "mock"

    agora_app_id: str = ""
    agora_app_certificate: str = ""
    agora_customer_id: str = ""
    agora_customer_secret: str = ""
    llm_api_key: str = ""
