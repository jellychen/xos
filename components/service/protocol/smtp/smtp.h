/**
 * @file smtp.h
 * @brief Declares the SMTP transaction parser.
 */

#ifndef XOS_SERVICE_SMTP_H
#define XOS_SERVICE_SMTP_H

#include "../../service.h"

namespace XOS::Service::Detail {

/**
 * @brief Holds one SMTP transaction between client commands.
 */
struct SmtpState {
    /**
     * @brief Current envelope and message bytes.
     */
    MailMessage message_;
    /**
     * @brief HELO or EHLO completed successfully.
     */
    bool greeted_ = false;
    /**
     * @brief MAIL FROM started a transaction.
     */
    bool sender_ = false;
    /**
     * @brief The client is sending message lines.
     */
    bool data_ = false;
    /**
     * @brief Discard an overlong message until its terminator.
     */
    bool rejected_ = false;
    /**
     * @brief The current data line is still being drained.
     */
    bool discard_ = false;
};

/**
 * @brief Process all complete SMTP lines in the stream buffer.
 * @param state Current SMTP session.
 * @param input Unconsumed wire bytes.
 * @param output Replies ready for transmission.
 * @param handler Application handler accepting a completed message.
 * @param filter Optional recipient policy.
 * @return True if the connection must close after its replies.
 */
bool ProcessSmtp(
    SmtpState&                        state,
    std::string&                      input,
    std::string&                      output,
    const EventLoop::MailHandler&     handler,
    const EventLoop::RecipientFilter& filter);

}  // namespace XOS::Service::Detail

#endif  // XOS_SERVICE_SMTP_H
