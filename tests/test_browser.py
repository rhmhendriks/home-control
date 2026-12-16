"""Smoke-test the local browser prototype using Playwright and Chromium."""
import logging
import os
from pathlib import Path
from playwright.sync_api import sync_playwright

LOG = logging.getLogger(__name__)
BASE = Path(__file__).resolve().parents[1] / 'prototype'


def main():
    """Verify key interactions without any HA connection."""
    with sync_playwright() as pw:
        browser = pw.chromium.launch(executable_path=os.environ.get('CHROMIUM_PATH') or None, args=['--no-sandbox'])
        page = browser.new_page(viewport={'width': 1360, 'height': 1000})
        errors = []
        page.on('pageerror', lambda error: errors.append(str(error)))
        # Inject local assets to avoid restricted file:// navigation in CI.
        page.set_content('<main id="app"></main>')
        page.add_style_tag(content=(BASE / 'style.css').read_text())
        page.add_script_tag(content=(BASE / 'app.js').read_text())
        assert page.locator('.ring').count() == 4
        assert page.locator('.event').count() == 3
        assert page.locator('.nav button span').count() == 0
        page.locator('[data-a="demo:local"]').click()
        assert page.locator('.ambient .now').count() == 1
        page.locator('[data-a="volpopup:0"]').click()
        assert page.locator('.dialog').count() == 1
        page.locator('[data-a="close"]').first.click()
        page.locator('[data-a="portrait"]').click()
        assert page.locator('.screen.portrait').count() == 1
        page.locator('.nav [data-a="rooms"]').click()
        page.locator('[data-a="floor:0"]').click()
        page.locator('[data-a="room:Keuken"]').click()
        assert page.get_by_text('Keukenlamp', exact=True).count() == 1
        assert page.get_by_text('Plafondlamp', exact=True).count() == 0
        page.locator('.nav [data-a="home"]').click()
        page.locator('[data-a="details:0"]').click()
        assert page.locator('.dialog').count() == 1
        page.locator('[data-a="close"]').first.click()
        page.locator('[data-a="source:0"]').first.click()
        page.locator('.dialog [data-a="mediatab:Spotify"]').click()
        page.locator('[data-a="spotify:0"]').click()
        assert page.get_by_text('Dreams', exact=True).count() >= 1
        page.locator('[data-a="ambient"]').click()
        page.locator('[data-a="cast:0"]').click()
        page.locator('[data-a="transfer:2"]').click()
        assert 'Keukenspeaker' in page.locator('.ambient .now').inner_text()
        assert not errors, errors
        LOG.info('Browser smoke tests passed; no JavaScript page errors.')
        browser.close()


if __name__ == '__main__':
    logging.basicConfig(level=logging.INFO)
    main()
