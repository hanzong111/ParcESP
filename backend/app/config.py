"""Settings loaded from environment / backend/.env. Secrets live only here, never on the device."""
from pathlib import Path
from typing import Literal

from pydantic_settings import BaseSettings, SettingsConfigDict

BACKEND_DIR = Path(__file__).resolve().parent.parent


class Settings(BaseSettings):
    model_config = SettingsConfigDict(env_file=BACKEND_DIR / ".env", extra="ignore")

    # Where SQLite and photos live.
    data_dir: Path = BACKEND_DIR / "data"
    # Seed demo orders/products on first start (empty database).
    seed_file: Path = BACKEND_DIR / "seed" / "demo.json"

    # --- Vision (Stage 1 label fallback, Stage 3 inspection) ---
    vision_mode: Literal["mock", "openai"] = "mock"
    openai_api_key: str = ""
    vision_model: str = "gpt-luna"          # confirm the exact model ID in your OpenAI dashboard
    # Inspection results below this confidence count as a fail.
    min_inspection_confidence: float = 0.6
    # mock only: what the fake inspector answers ("pass" or "fail").
    mock_inspection: Literal["pass", "fail"] = "pass"

    # --- Voice (Agora Conversational AI, managed mode) ---
    voice_mode: Literal["mock", "agora"] = "mock"
    agora_app_id: str = ""
    agora_app_certificate: str = ""       # empty = no tokens (testing mode, UNCONFIRMED for agents)
    agora_customer_id: str = ""
    agora_customer_secret: str = ""
    agora_llm_model: str = "gpt-4.1-mini"  # Agora-managed model
    # Public HTTPS URL of this backend (cloudflared/ngrok) so the agent's tools can reach us.
    public_base_url: str = ""

    # --- Misc ---
    supervisor_pin: str = "0000"
    # Each stage-1 scan of the ORD-2000 label starts a fresh ORD-20xx order (app/demo_orders.py).
    demo_rollover: bool = True
    default_packer: str = "Demo Packer"
    # Web station (Next.js dev server) origins allowed to call the API directly.
    cors_origins: list[str] = ["http://localhost:3000"]
