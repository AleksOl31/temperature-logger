#include "galileosky_delivery.h"

#include <assert.h>
#include <string.h>

int main(void) {
    TlGalileoskyDelivery delivery;
    TlGalileoskyDeliveryLinkStatus status;

    memset(&delivery, 0, sizeof(delivery));
    status = tl_galileosky_delivery_link_status(NULL, false, 0U);
    assert(status.state == TL_GALILEOSKY_LINK_TX_DISABLED);

    status = tl_galileosky_delivery_link_status(&delivery, true, 100U);
    assert(status.state == TL_GALILEOSKY_LINK_WAITING_CONFIRMATION);
    assert(!status.has_valid_ack && status.ack_received == 0U);

    delivery.diagnostics.has_valid_ack = true;
    delivery.diagnostics.last_ack_ms = UINT32_MAX - 100U;
    delivery.diagnostics.ack_received = 7U;
    delivery.diagnostics.ack_timeout = 2U;
    status = tl_galileosky_delivery_link_status(&delivery, true, 100U);
    assert(status.state == TL_GALILEOSKY_LINK_CONFIRMED);
    assert(status.has_valid_ack && status.ack_received == 7U &&
           status.ack_timeout == 2U && status.last_ack_ms == UINT32_MAX - 100U);

    status = tl_galileosky_delivery_link_status(
        &delivery, true, 100U + TL_GALILEOSKY_ACK_CONFIRMATION_FRESH_MS);
    assert(status.state == TL_GALILEOSKY_LINK_NO_CONFIRMATION);
    return 0;
}
