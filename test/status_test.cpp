#include <cppfig/status.h>
#include <gtest/gtest.h>

#include <array>
#include <string>
#include <string_view>
#include <utility>

namespace cppfig::test {
namespace {

    /// One error code with its factory and checker.
    struct ErrorKind {
        StatusCode code;
        Status (*make)(std::string);
        bool (*is)(const Status&) noexcept;
    };

    constexpr std::array<ErrorKind, 3> kErrorKinds { {
        { .code = StatusCode::kNotFound, .make = &NotFoundError, .is = &IsNotFound },
        { .code = StatusCode::kInvalidArgument, .make = &InvalidArgumentError, .is = &IsInvalidArgument },
        { .code = StatusCode::kInternal, .make = &InternalError, .is = &IsInternal },
    } };

    TEST(StatusTest, OkStatusHasNoCodeAndNoMessage)
    {
        const Status ok = OkStatus();
        EXPECT_TRUE(ok.ok());
        EXPECT_EQ(ok.code(), StatusCode::kOk);
        EXPECT_TRUE(ok.message().empty());
        for (const ErrorKind& kind : kErrorKinds) {
            EXPECT_FALSE(kind.is(ok));
        }
    }

    TEST(StatusTest, AnOkCodeDropsTheMessage)
    {
        const Status status(StatusCode::kOk, "ignored");
        EXPECT_TRUE(status.ok());
        EXPECT_TRUE(status.message().empty());
    }

    TEST(StatusTest, EachFactoryMakesItsCodeAndOnlyItsCheckerMatches)
    {
        for (const ErrorKind& kind : kErrorKinds) {
            const Status status = kind.make("what went wrong");
            EXPECT_FALSE(status.ok());
            EXPECT_EQ(status.code(), kind.code);
            EXPECT_EQ(status.message(), "what went wrong");
            for (const ErrorKind& other : kErrorKinds) {
                EXPECT_EQ(other.is(status), other.code == kind.code);
            }
        }
    }

    TEST(StatusTest, NotFoundErrorCarriesItsCodeAndMessage)
    {
        const Status status = NotFoundError("configuration file 'app.conf' does not exist");
        EXPECT_TRUE(IsNotFound(status));
        EXPECT_EQ(status.code(), StatusCode::kNotFound);
        EXPECT_EQ(status.message(), "configuration file 'app.conf' does not exist");
    }

    TEST(StatusTest, CopiesAreIndependent)
    {
        Status original = NotFoundError("original");
        const Status copy = original;
        original = InternalError("replaced");
        EXPECT_TRUE(IsNotFound(copy));
        EXPECT_EQ(copy.message(), "original");

        Status assigned;
        assigned = copy;
        EXPECT_TRUE(IsNotFound(assigned));
        EXPECT_EQ(assigned.message(), "original");
    }

    TEST(StatusTest, MovingTransfersTheError)
    {
        Status source = NotFoundError("moved");
        const Status target = std::move(source);
        EXPECT_TRUE(IsNotFound(target));
        EXPECT_EQ(target.message(), "moved");
    }

    TEST(StatusOrTest, HoldsAValueOrAnyErrorCode)
    {
        const StatusOr<int> value = 42;
        ASSERT_TRUE(value.has_value());
        EXPECT_EQ(*value, 42);

        for (const ErrorKind& kind : kErrorKinds) {
            const StatusOr<int> error = kind.make("failed");
            EXPECT_FALSE(error.has_value());
            EXPECT_FALSE(error);
            EXPECT_EQ(error.error().code(), kind.code);
            EXPECT_TRUE(kind.is(error.error()));
        }
    }

    /// The kind of function kNotFound is meant for: one built on cppfig that
    /// looks something up and reports its absence.
    auto FindPort(std::string_view name) -> StatusOr<int>
    {
        if (name == "http") {
            return 80;
        }
        return NotFoundError("no port named '" + std::string(name) + "'");
    }

    TEST(StatusOrTest, PropagatesNotFoundFromALookup)
    {
        const auto found = FindPort("http");
        ASSERT_TRUE(found.has_value());
        EXPECT_EQ(*found, 80);

        auto missing = FindPort("gopher");
        ASSERT_FALSE(missing.has_value());
        EXPECT_TRUE(IsNotFound(missing.error()));
        const Status error = std::move(missing).error();
        EXPECT_EQ(error.message(), "no port named 'gopher'");
    }

}  // namespace
}  // namespace cppfig::test
